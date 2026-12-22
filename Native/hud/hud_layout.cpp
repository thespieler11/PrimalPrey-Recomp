#include "hud/hud_layout.hpp"

#include "assets.hpp"
#include "core/sound_refs.hpp"
#include "core/stex.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <exception>
#include <limits>

namespace pp::hud {

namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kDegToRad = kPi / 180.0f;
constexpr float kRadToDeg = 180.0f / kPi;

float clampf(float v, float lo, float hi) noexcept {
    if (!(v > lo)) return lo;
    if (v > hi) return hi;
    return v;
}

float clampToFloat(double v) noexcept {
    if (!std::isfinite(v)) return 0.0f;
    constexpr double kMaxF = static_cast<double>(std::numeric_limits<float>::max());
    return static_cast<float>(std::clamp(v, -kMaxF, kMaxF));
}

const sss::Object* findTagsObject(const sss::Document& doc) {
    const auto& objs = doc.objects();
    for (const auto& obj : objs) {
        if (normalizeAsciiLower(obj.name) == "tags") {
            return &obj;
        }
    }
    if (!objs.empty()) return &objs.front();
    return nullptr;
}

std::string getTagValueLower(const sss::Object& obj, std::string_view key) {
    const std::string target = normalizeAsciiLower(key);
    for (const auto& field : obj.fields) {
        if (normalizeAsciiLower(field.key) == target) {
            if (const auto* s = std::get_if<std::string>(&field.value)) {
                return normalizeAsciiLower(*s);
            }
        }
    }
    return {};
}

} // namespace

const char* crosshairBlendModeName(CrosshairBlendMode mode) noexcept {
    switch (mode) {
    case CrosshairBlendMode::Modulate2X: return "modulate2x";
    case CrosshairBlendMode::Additive:   return "additive";
    case CrosshairBlendMode::Multiply:   return "multiply";
    case CrosshairBlendMode::AlphaBlend: return "alpha_blend";
    case CrosshairBlendMode::Unknown:
    default:                             return "unknown";
    }
}

CrosshairBlendMode parseCrosshairBlendMode(const pp::sss::Document& doc) {
    const sss::Object* tags = findTagsObject(doc);
    if (!tags) return CrosshairBlendMode::Unknown;

    const std::string src = getTagValueLower(*tags, "TXT-RSSrcBlend");
    const std::string dst = getTagValueLower(*tags, "TXT-RSDstBlend");
    if (src == "dstcolor" && dst == "srccolor") {
        return CrosshairBlendMode::Modulate2X;
    }
    if (src == "one" && dst == "one") {
        return CrosshairBlendMode::Additive;
    }
    if (src == "zero" && dst == "srccolor") {
        return CrosshairBlendMode::Multiply;
    }
    if (src == "srcalpha" && dst == "invsrcalpha") {
        return CrosshairBlendMode::AlphaBlend;
    }
    return CrosshairBlendMode::Unknown;
}

const char* reticleSpriteStem(ReticleMode mode, ReticleColor color) noexcept {
    switch (mode) {
    case ReticleMode::Indicator:
        return (color == ReticleColor::Red) ? "crosshair_red" : "crosshair_green";
    case ReticleMode::Scope:
        return "scope";
    case ReticleMode::Binoculars:
        return "binoculars";
    case ReticleMode::Default:
    default:
        break;
    }
    switch (color) {
    case ReticleColor::Red:     return "crosshair_red";
    case ReticleColor::Green:
    case ReticleColor::Neutral:
    default:                    return "crosshair_green";
    }
}

const char* blipSpriteStem(CompassBlipKind kind) noexcept {
    switch (kind) {
    case CompassBlipKind::Player: return "tsu_blip_player";
    case CompassBlipKind::Dino:   return "tsu_blip_dino";
    case CompassBlipKind::Goal:   return "tsu_blip_goal";
    case CompassBlipKind::Item:   return "tsu_blip_item";
    default:                      return "tsu_blip_dino";
    }
}

const char* ammoIconSpriteStem(HudAmmoIcon icon) noexcept {
    switch (icon) {
    case HudAmmoIcon::Shell:   return "hud_icon_shell";
    case HudAmmoIcon::Tranq:   return "hud_icon_tranq";
    case HudAmmoIcon::Battery: return "hud_icon_battery";
    case HudAmmoIcon::Bullet:
    default:                   return "hud_icon_bullet";
    }
}

const char* hudBarSpriteStem(HudBarState state, bool solid) noexcept {
    if (solid) {
        switch (state) {
        case HudBarState::Full:        return "hud_bar_solid_full";
        case HudBarState::Empty:       return "hud_bar_solid_empty";
        case HudBarState::Unavailable: return "hud_bar_solid_unavailable";
        default:                       return "hud_bar_solid_empty";
        }
    }
    switch (state) {
    case HudBarState::Full:        return "hud_bar_full";
    case HudBarState::Empty:       return "hud_bar_empty";
    case HudBarState::Unavailable: return "hud_bar_unavailable";
    default:                       return "hud_bar_empty";
    }
}

const char* hudDigitSpriteStem(int digit) noexcept {
    static constexpr std::array<const char*, 10> kStems = {
        "hud_icon_0", "hud_icon_1", "hud_icon_2", "hud_icon_3", "hud_icon_4",
        "hud_icon_5", "hud_icon_6", "hud_icon_7", "hud_icon_8", "hud_icon_9",
    };
    if (digit < 0 || digit > 9) return "hud_icon_0";
    return kStems[static_cast<std::size_t>(digit)];
}

ReticleLayout computeReticleLayout(float viewportW,
                                   float viewportH,
                                   ReticleMode mode,
                                   ReticleColor color,
                                   float spreadPixels) {
    ReticleLayout layout;
    layout.mode = mode;
    layout.color = color;

    const double safeW = (std::isfinite(viewportW) && viewportW > 0.0f) ? static_cast<double>(viewportW) : 0.0;
    const double safeH = (std::isfinite(viewportH) && viewportH > 0.0f) ? static_cast<double>(viewportH) : 0.0;
    const double cx = safeW * 0.5;
    const double cy = safeH * 0.5;
    constexpr double kMaxSafeSpread = 1.0e18;
    const double spread =
        (std::isfinite(spreadPixels) && spreadPixels > 0.0f)
            ? std::min(static_cast<double>(spreadPixels), kMaxSafeSpread)
            : 0.0;

    HudColorRgba tint{255, 255, 255, 255};
    if (color == ReticleColor::Green) tint = {96, 255, 96, 255};
    if (color == ReticleColor::Red)   tint = {255, 72, 72, 255};

    const double hudScale =
        (safeW > 0.0 && safeH > 0.0)
            ? std::max(0.5, std::min(safeW / 640.0, safeH / 480.0))
            : 1.0;

    // Base reticle dimensions authored at 640x480 and scaled uniformly to the active viewport.
    double size = (32.0 + spread * 2.0) * hudScale; // PLACEHOLDER: pending PrimalPrey.exe parity
    if (mode == ReticleMode::Scope) {
        size = std::min(safeW, safeH) * 0.72;
    } else if (mode == ReticleMode::Binoculars) {
        size = std::min(safeW, safeH) * 0.85;
    } else if (mode == ReticleMode::Indicator) {
        size = (48.0 + spread * 2.0) * hudScale;
    }
    const float sizeF = clampToFloat(size);

    HudSpriteCommand primary;
    primary.id = "reticle_primary";
    primary.textureStem = reticleSpriteStem(mode, color);
    primary.rect = {clampToFloat(cx - size * 0.5), clampToFloat(cy - size * 0.5), sizeF, sizeF};
    primary.tint = (mode == ReticleMode::Default && color == ReticleColor::Green)
                       ? HudColorRgba{255, 255, 255, 255}
                       : tint;
    primary.blend = (mode == ReticleMode::Default && color == ReticleColor::Green)
                        ? CrosshairBlendMode::AlphaBlend
                        : CrosshairBlendMode::Modulate2X;
    primary.layer = 5;
    layout.sprites.push_back(std::move(primary));

    if (mode == ReticleMode::Indicator) {
        const double ringSize = size + 16.0 * hudScale;
        const float ringSizeF = clampToFloat(ringSize);
        HudSpriteCommand ring;
        ring.id = "reticle_indicator_ring";
        ring.textureStem = (color == ReticleColor::Red) ? "crosshair_red" : "crosshair_green";
        ring.rect = {clampToFloat(cx - ringSize * 0.5), clampToFloat(cy - ringSize * 0.5), ringSizeF, ringSizeF};
        ring.tint = tint;
        ring.blend = CrosshairBlendMode::Additive;
        ring.layer = 4;
        layout.sprites.push_back(std::move(ring));
    }

    // Only emit a separate center dot for non-default modes; crosshair_green already
    // provides the clean green 3-prong reticle with thin dark ring.
    if (mode != ReticleMode::Default) {
        const double dotSize = 4.0 * hudScale;
        HudSpriteCommand dot;
        dot.id = "reticle_dot";
        dot.textureStem = (color == ReticleColor::Red)
                              ? "crosshair_red"
                              : "crosshair_green";
        dot.rect = {clampToFloat(cx - dotSize * 0.5), clampToFloat(cy - dotSize * 0.5),
                    static_cast<float>(dotSize), static_cast<float>(dotSize)};
        dot.tint = tint;
        dot.blend = CrosshairBlendMode::AlphaBlend;
        dot.layer = 6;
        layout.sprites.push_back(std::move(dot));
    }

    return layout;
}

std::array<CrosshairBarSegment, kCrosshairBarSegmentCount>
computeCrosshairBarSegments(float normalizedValue,
                            bool alternatePalette,
                            bool barHidden) {
    // Thresholds matching SDECrosshair::vtable[4] (0x0044010A):
    // 0.1..0.9 from floats_and_tables.txt, plus 1.0 for the 100% cap segment.
    static constexpr std::array<float, kCrosshairBarSegmentCount> kThresholds = {
        0.1f, 0.2f, 0.3f, 0.4f, 0.5f, 0.6f, 0.7f, 0.8f, 0.9f, 1.0f,
    };
    const int stride = alternatePalette ? kCrosshairBarPaletteStride : 0;
    const int frameOff = kCrosshairBarFrameOff + stride;
    const int frameDim = kCrosshairBarFrameDim + stride;
    const int frameActive = kCrosshairBarFrameActive + stride;

    const float v = clampf(normalizedValue, 0.0f, 1.0f);
    std::array<CrosshairBarSegment, kCrosshairBarSegmentCount> out{};
    for (std::size_t i = 0; i < kCrosshairBarSegmentCount; ++i) {
        const int pct = static_cast<int>((i + 1) * 10);
        const bool lit = v >= kThresholds[i] - 1e-5f;
        // Exact write order from 0x004401B9..0x0044021A:
        //   default dim (1/4), active (2/5) if lit, off (0/3) if barHidden ([this+0xa4] > 0).
        int frame = frameDim;
        if (lit) {
            frame = frameActive;
        }
        if (barHidden) {
            frame = frameOff;
        }
        CrosshairBarSegment seg;
        seg.percentLabel = pct;
        seg.name = "bar_right_" + std::to_string(pct);
        seg.threshold = kThresholds[i];
        seg.lit = lit && !barHidden;
        seg.alternatePalette = alternatePalette;
        seg.frameIndex = frame;
        out[i] = std::move(seg);
    }
    return out;
}

bool CrosshairTargetProbe::shouldRaycast(std::uint32_t nowTickMs) const noexcept {
    if (!initialized) {
        return true;
    }
    // Unsigned subtraction handles 32-bit GetTickCount() wraparound cleanly.
    // Original comparison at 0x00441449..0x00441452: jbe skips when now <= last + 250.
    return static_cast<std::uint32_t>(nowTickMs - lastRaycastTickMs) >
           kCrosshairTargetRaycastIntervalMs;
}

float CrosshairTargetProbe::recordResult(std::uint32_t nowTickMs,
                                         float rawDistance) noexcept {
    initialized = true;
    lastRaycastTickMs = nowTickMs;
    if (!(rawDistance >= 0.0f && rawDistance <= kCrosshairTargetRaycastRange)) {
        lastDistance = kCrosshairTargetNoHitDistance;
    } else {
        lastDistance = rawDistance;
    }
    return lastDistance;
}

void CrosshairTargetProbe::reset() noexcept {
    lastRaycastTickMs = 0;
    lastDistance = kCrosshairTargetNoHitDistance;
    initialized = false;
}

float normalizeAngleDeg(float deg) noexcept {
    if (!std::isfinite(deg)) return 0.0f;
    float a = std::fmod(deg, 360.0f);
    if (a < 0.0f) a += 360.0f;
    // Tiny negative values (e.g. -1e-8f) round up to 360.0f after adding 360.0f in float.
    if (a >= 360.0f) a = 0.0f;
    return a;
}

const char* windDirectionCardinal(float deg) noexcept {
    static constexpr std::array<const char*, 8> kCardinals = {
        "N", "NE", "E", "SE", "S", "SW", "W", "NW"};
    const float norm = normalizeAngleDeg(deg);
    const std::size_t idx = static_cast<std::size_t>((norm + 22.5f) / 45.0f) % 8u;
    return kCardinals[idx];
}

float computeBearingDegrees(float dx, float dz) noexcept {
    if (std::fabs(dx) < 1e-6f && std::fabs(dz) < 1e-6f) return 0.0f;
    // +Z is North (0 deg), +X is East (90 deg), clockwise.
    return normalizeAngleDeg(std::atan2(dx, dz) * kRadToDeg);
}

float computeRelativeBearingDegrees(float targetBearingDeg,
                                    float viewerYawDeg) noexcept {
    if (!std::isfinite(targetBearingDeg) || !std::isfinite(viewerYawDeg)) {
        return 0.0f;
    }
    float rel = normalizeAngleDeg(targetBearingDeg) - normalizeAngleDeg(viewerYawDeg);
    rel = normalizeAngleDeg(rel);
    if (rel > 180.0f) rel -= 360.0f;
    return rel;
}

ProjectedBlip projectRadarBlip(float viewerX,
                               float viewerZ,
                               float viewerYawDeg,
                               float radarRange,
                               float compassFovDeg,
                               const RadarBlipInput& input) noexcept {
    ProjectedBlip out;
    out.id = input.id;
    out.kind = input.kind;

    const double rawDx =
        (std::isfinite(input.worldX) && std::isfinite(viewerX))
            ? (static_cast<double>(input.worldX) - static_cast<double>(viewerX))
            : 0.0;
    const double rawDz =
        (std::isfinite(input.worldZ) && std::isfinite(viewerZ))
            ? (static_cast<double>(input.worldZ) - static_cast<double>(viewerZ))
            : 0.0;
    const double rawDist = std::hypot(rawDx, rawDz);
    const double maxF = static_cast<double>(std::numeric_limits<float>::max());
    out.distance = (std::isfinite(rawDist) && rawDist > 0.0)
                       ? static_cast<float>(std::min(rawDist, maxF))
                       : 0.0f;
    const double bearingDeg =
        (std::fabs(rawDx) < 1e-6 && std::fabs(rawDz) < 1e-6)
            ? 0.0
            : std::atan2(rawDx, rawDz) * (180.0 / 3.14159265358979323846);
    out.worldBearingDeg = normalizeAngleDeg(static_cast<float>(bearingDeg));
    out.relativeBearingDeg = computeRelativeBearingDegrees(out.worldBearingDeg, viewerYawDeg);

    const double safeRange =
        (std::isfinite(radarRange) && radarRange > 0.001f) ? static_cast<double>(radarRange) : 1.0;
    double normDist = rawDist / safeRange;
    if (!std::isfinite(normDist) || normDist < 0.0) {
        normDist = 0.0;
    } else if (normDist > 1.0) {
        normDist = 1.0;
        out.clampedToEdge = true;
    }

    const float relRad = out.relativeBearingDeg * kDegToRad;
    const float normDistF = static_cast<float>(normDist);
    out.radarX = std::sin(relRad) * normDistF;
    out.radarY = -std::cos(relRad) * normDistF;

    const double safeFov =
        (std::isfinite(compassFovDeg) && compassFovDeg > 1.0f)
            ? static_cast<double>(compassFovDeg)
            : 120.0;
    const double halfFov = safeFov * 0.5;
    out.visibleOnCompassStrip =
        static_cast<double>(std::fabs(out.relativeBearingDeg)) <= halfFov;
    out.compassStripU = clampf(
        static_cast<float>(0.5 + static_cast<double>(out.relativeBearingDeg) / safeFov),
        0.0f,
        1.0f);
    return out;
}

std::vector<HudSpriteCommand> computeRadarDiscLayout(
    const RadarDiscConfig& disc,
    float viewerYawDeg,
    const std::vector<ProjectedBlip>& projectedBlips) {
    std::vector<HudSpriteCommand> out;
    const float d = (std::isfinite(disc.diameter) && disc.diameter > 1.0f) ? disc.diameter : 1.0f;
    const double r = static_cast<double>(d) * 0.5;
    const double cx = std::isfinite(disc.centerX) ? static_cast<double>(disc.centerX) : 0.0;
    const double cy = std::isfinite(disc.centerY) ? static_cast<double>(disc.centerY) : 0.0;
    const float left = clampToFloat(cx - r);
    const float top = clampToFloat(cy - r);
    const double usableR = r * 0.82; // Keep blips inside the outer compass bezel.

    HudSpriteCommand bg;
    bg.id = "radar_disc_bg";
    bg.textureStem = "tsu";
    bg.rect = {left, top, d, d};
    bg.layer = 1;
    out.push_back(std::move(bg));

    if (disc.showMapLayer) {
        HudSpriteCommand mapLayer;
        mapLayer.id = "radar_disc_map";
        mapLayer.textureStem = "tsu_map";
        mapLayer.rect = {left, top, d, d};
        mapLayer.layer = 2;
        out.push_back(std::move(mapLayer));
    }

    HudSpriteCommand compass;
    compass.id = "radar_disc_compass";
    compass.textureStem = "tsu_compass";
    compass.rect = {left, top, d, d};
    compass.rotationRad = -normalizeAngleDeg(viewerYawDeg) * kDegToRad;
    compass.layer = 2;
    out.push_back(std::move(compass));

    if (disc.showBeamLayer) {
        HudSpriteCommand beam;
        beam.id = "radar_disc_beam";
        beam.textureStem = "tsu_beam";
        beam.rect = {left, top, d, d};
        beam.rotationRad = normalizeAngleDeg(disc.beamAngleDeg) * kDegToRad;
        beam.blend = CrosshairBlendMode::Additive;
        beam.layer = 2;
        out.push_back(std::move(beam));
    }

    const float blipSize =
        (std::isfinite(disc.blipSize) && disc.blipSize > 1.0f) ? disc.blipSize : 10.0f;
    const double halfBlip = static_cast<double>(blipSize) * 0.5;
    HudSpriteCommand player;
    player.id = "radar_blip_player";
    player.textureStem = blipSpriteStem(CompassBlipKind::Player);
    player.rect = {clampToFloat(cx - halfBlip), clampToFloat(cy - halfBlip),
                   blipSize, blipSize};
    player.layer = 4;
    out.push_back(std::move(player));

    for (const auto& p : projectedBlips) {
        HudSpriteCommand b;
        b.id = "radar_blip_" + p.id;
        b.textureStem = blipSpriteStem(p.kind);
        const double rx = std::isfinite(p.radarX) ? static_cast<double>(p.radarX) : 0.0;
        const double ry = std::isfinite(p.radarY) ? static_cast<double>(p.radarY) : 0.0;
        const double px = cx + rx * usableR;
        const double py = cy + ry * usableR;
        b.rect = {clampToFloat(px - halfBlip), clampToFloat(py - halfBlip), blipSize, blipSize};
        b.layer = 3;
        out.push_back(std::move(b));
    }

    return out;
}

float BitmapFontMetrics::measureTextWidth(std::string_view text,
                                          float scale) const noexcept {
    if (text.empty()) return 0.0f;
    const double s = (std::isfinite(scale) && scale > 0.0f) ? static_cast<double>(scale) : 1.0;
    const double gw = (std::isfinite(glyphWidth) && glyphWidth >= 0.0f) ? static_cast<double>(glyphWidth) : 0.0;
    const double ax = (std::isfinite(advanceX) && advanceX >= 0.0f) ? static_cast<double>(advanceX) : 0.0;
    const double w = (text.size() == 1)
                         ? gw * s
                         : (static_cast<double>(text.size() - 1) * ax + gw) * s;
    constexpr double kMaxF = static_cast<double>(std::numeric_limits<float>::max());
    return (std::isfinite(w) && w >= 0.0 && w <= kMaxF) ? static_cast<float>(w) : 0.0f;
}

std::vector<HudSpriteCommand> layoutNumericDigits(int value,
                                                  float x,
                                                  float y,
                                                  float digitW,
                                                  float digitH,
                                                  float spacing,
                                                  std::string_view idPrefix) {
    const int clamped = (value < 0) ? 0 : value;
    const std::string s = std::to_string(clamped);
    std::vector<HudSpriteCommand> out;
    out.reserve(s.size());

    double curX = std::isfinite(x) ? static_cast<double>(x) : 0.0;
    const float safeY = std::isfinite(y) ? y : 0.0f;
    const float safeW = (std::isfinite(digitW) && digitW >= 0.0f) ? digitW : 0.0f;
    const float safeH = (std::isfinite(digitH) && digitH >= 0.0f) ? digitH : 0.0f;
    const float safeSpacing = std::isfinite(spacing) ? spacing : 0.0f;
    const double maxF = static_cast<double>(std::numeric_limits<float>::max());
    for (std::size_t i = 0; i < s.size(); ++i) {
        const int d = s[i] - '0';
        const float drawX = static_cast<float>(std::clamp(curX, -maxF, maxF));
        HudSpriteCommand cmd;
        cmd.id = std::string(idPrefix) + "_" + std::to_string(i);
        cmd.textureStem = hudDigitSpriteStem(d);
        cmd.rect = {drawX, safeY, safeW, safeH};
        cmd.layer = 8;
        out.push_back(std::move(cmd));
        curX += static_cast<double>(safeW) + static_cast<double>(safeSpacing);
    }
    return out;
}

HudScreenAnchors computeHudScreenAnchors(float viewportW,
                                         float viewportH,
                                         float margin) noexcept {
    HudScreenAnchors anchors{};
    const double w = (std::isfinite(viewportW) && viewportW > 1.0f)
                         ? static_cast<double>(viewportW)
                         : 1.0;
    const double h = (std::isfinite(viewportH) && viewportH > 1.0f)
                         ? static_cast<double>(viewportH)
                         : 1.0;
    const double m = (std::isfinite(margin) && margin > 0.0f)
                         ? static_cast<double>(margin)
                         : 0.0;

    // Exact screens.scr group positions (yb = viewport height):
    //   hudweapon:  0, yb-80, 200, yb-60
    //   hudcallbox: 0, yb-80, 200, yb-60 (shares slot with hudweapon)
    //   hudtime:    0, yb-50, 200, yb-25
    const double slotW = std::min(200.0, w);
    anchors.hudWeapon = {0.0f,
                         clampToFloat(std::max(0.0, h - 80.0)),
                         clampToFloat(slotW),
                         clampToFloat(std::min(20.0, h))};

    anchors.hudCallbox = {0.0f,
                          clampToFloat(std::max(0.0, h - 80.0)),
                          clampToFloat(slotW),
                          clampToFloat(std::min(20.0, h))};

    anchors.hudTime = {0.0f,
                       clampToFloat(std::max(0.0, h - 50.0)),
                       clampToFloat(slotW),
                       clampToFloat(std::min(25.0, h))};

    // screens.scr:hiresbinoc (0x005F16B8) vs screens.scr:lowresbinoc (0x005F16E4)
    // Place beneath the top-center circular compass dial (diameter min(72, min(w,h)*0.14))
    // so binoculars/scope target telemetry never overlaps hud_compass_strip.
    anchors.binocHighRes = (w >= 800.0); // PLACEHOLDER: pending PrimalPrey.exe parity
    const double binocW = anchors.binocHighRes
                              ? std::min(280.0, w * 0.32)
                              : std::min(220.0, w * 0.38); // PLACEHOLDER: pending PrimalPrey.exe parity
    const double binocH = anchors.binocHighRes ? 56.0 : 44.0; // PLACEHOLDER: pending PrimalPrey.exe parity
    const double compassDia = std::min(72.0, std::min(w, h) * 0.14);
    anchors.binocInfo = {clampToFloat(w * 0.5 - binocW * 0.5),
                         clampToFloat(m + compassDia + 6.0),
                         clampToFloat(binocW),
                         clampToFloat(binocH)};

    return anchors;
}

HudLayout computeHudLayout(const HudConfig& config, const HudSnapshot& snapshot) {
    HudLayout layout;
    const float w =
        (std::isfinite(config.viewportWidth) && config.viewportWidth > 0.0f)
            ? config.viewportWidth
            : 0.0f;
    const float h =
        (std::isfinite(config.viewportHeight) && config.viewportHeight > 0.0f)
            ? config.viewportHeight
            : 0.0f;
    const float margin = 16.0f; // PLACEHOLDER: pending PrimalPrey.exe parity

    layout.anchors = computeHudScreenAnchors(w, h, margin);

    layout.reticle = computeReticleLayout(
        w,
        h,
        snapshot.reticleMode,
        snapshot.reticleColor,
        snapshot.reticleSpreadPixels);

    for (const auto& sprite : layout.reticle.sprites) {
        layout.sprites.push_back(sprite);
    }

    // Optional SDECrosshair 10-segment bar (0x0044010A, bar_right_10..100).
    if (std::isfinite(snapshot.crosshairBarValue) && snapshot.crosshairBarValue >= 0.0f) {
        const auto segments = computeCrosshairBarSegments(
            snapshot.crosshairBarValue,
            snapshot.crosshairBarAlternatePalette);
        layout.crosshairBar.assign(segments.begin(), segments.end());

        const double cx = static_cast<double>(w) * 0.5;
        const double cy = static_cast<double>(h) * 0.5;
        const double segW = 4.0;  // PLACEHOLDER: pending PrimalPrey.exe parity
        const double segH = 12.0; // PLACEHOLDER: pending PrimalPrey.exe parity
        const double segStep = segW + 2.0;
        const double startX = cx + 28.0; // PLACEHOLDER: pending PrimalPrey.exe parity
        for (std::size_t i = 0; i < segments.size(); ++i) {
            const auto& seg = segments[i];
            HudSpriteCommand cmd;
            cmd.id = "hud_crosshair_" + seg.name;
            cmd.textureStem = seg.lit
                                  ? hudBarSpriteStem(HudBarState::Full, true)
                                  : hudBarSpriteStem(HudBarState::Empty, true);
            cmd.rect = {clampToFloat(startX + static_cast<double>(i) * segStep),
                        clampToFloat(cy - segH * 0.5),
                        static_cast<float>(segW),
                        static_cast<float>(segH)};
            cmd.tint = seg.lit
                           ? (seg.alternatePalette ? HudColorRgba{255, 196, 64, 255}
                                                   : HudColorRgba{120, 255, 120, 255})
                           : HudColorRgba{80, 80, 80, 140};
            cmd.layer = 6;
            layout.sprites.push_back(std::move(cmd));
        }
    }

    if (!config.clHud) {
        return layout;
    }

    // Scale factor from the 640x480 authored HUD layout to the active resolution.
    const double hudScale =
        (w > 0.0f && h > 0.0f)
            ? std::max(0.5, std::min(static_cast<double>(w) / 640.0, static_cast<double>(h) / 480.0))
            : 1.0;

    // Bottom-center green circular half-dial compass tucked at the very bottom edge.
    // The authentic asset (hud_compass / compass.jpg) is a square N/E/S/W ring; placing
    // its center near y = h clips the lower half so the upper half forms the half-dial.
    const double compassDiaD = 88.0 * hudScale;
    const double compassXD = (static_cast<double>(w) - compassDiaD) * 0.5;
    const double compassYD = static_cast<double>(h) - compassDiaD * 0.52;
    const double compassCx = compassXD + compassDiaD * 0.5;
    const double compassCy = compassYD + compassDiaD * 0.5;
    const double compassBlipRadius = compassDiaD * 0.36;
    const float compassDia = clampToFloat(compassDiaD);
    const float compassX = clampToFloat(compassXD);
    const float compassY = clampToFloat(compassYD);
    {
        HudSpriteCommand compass;
        compass.id = "hud_compass_strip";
        compass.textureStem = "hud_compass";
        compass.rect = {compassX, compassY, compassDia, compassDia};
        compass.rotationRad = -normalizeAngleDeg(snapshot.viewerYawDeg) * kDegToRad;
        compass.layer = 4;
        layout.sprites.push_back(std::move(compass));
    }

    // Project radar/compass blips.
    layout.projectedBlips.reserve(snapshot.blips.size());
    for (const auto& blip : snapshot.blips) {
        ProjectedBlip p = projectRadarBlip(
            snapshot.viewerX,
            snapshot.viewerZ,
            snapshot.viewerYawDeg,
            config.radarRange,
            config.compassFovDeg,
            blip);

        if (p.visibleOnCompassStrip) {
            const double blipSizeD = 6.0 * hudScale;
            const float blipSize = static_cast<float>(blipSizeD);
            const float relRad = p.relativeBearingDeg * kDegToRad;
            const double bx = compassCx + std::sin(relRad) * compassBlipRadius;
            const double by = compassCy - std::cos(relRad) * compassBlipRadius;
            if (by <= static_cast<double>(h) - blipSizeD * 0.25) {
                HudSpriteCommand b;
                b.id = "compass_blip_" + p.id;
                b.textureStem = blipSpriteStem(p.kind);
                b.rect = {clampToFloat(bx - blipSizeD * 0.5),
                          clampToFloat(by - blipSizeD * 0.5),
                          blipSize, blipSize};
                b.layer = 5;
                layout.sprites.push_back(std::move(b));
            }
        }
        layout.projectedBlips.push_back(std::move(p));
    }

    double radarBottomY = static_cast<double>(margin);
    if (config.showRadarDisc) {
        RadarDiscConfig disc;
        const double discDia = std::min(148.0, std::min(static_cast<double>(w), static_cast<double>(h)) * 0.22);
        disc.diameter = clampToFloat(discDia);
        disc.centerX = clampToFloat(static_cast<double>(margin) + discDia * 0.5);
        disc.centerY = clampToFloat(static_cast<double>(margin) + discDia * 0.5);
        radarBottomY = static_cast<double>(margin) + discDia;
        // Animate the circular TSU sweep beam deterministically from missionTimeSeconds
        // (one full 360-degree clockwise sweep every 4 seconds).
        if (std::isfinite(snapshot.missionTimeSeconds) && snapshot.missionTimeSeconds > 0.0f) {
            disc.beamAngleDeg = normalizeAngleDeg(snapshot.missionTimeSeconds * 90.0f);
        }
        auto discSprites = computeRadarDiscLayout(disc, snapshot.viewerYawDeg, layout.projectedBlips);
        for (auto& s : discSprites) {
            layout.sprites.push_back(std::move(s));
        }
    }

    const float safeLineSpacing =
        (std::isfinite(config.font.lineSpacing) && config.font.lineSpacing >= 0.0f)
            ? config.font.lineSpacing
            : 0.0f;
    const float safeGlyphHeight =
        (std::isfinite(config.font.glyphHeight) && config.font.glyphHeight >= 0.0f)
            ? config.font.glyphHeight
            : 0.0f;

    // Precompute callbox bounds (including upward growth for multi-line banners)
    // so bottom-left vitals stack cleanly above it without overlap.
    HudRect callboxBgRect = layout.anchors.hudCallbox;
    std::size_t cbLineCount = 0u;
    if (snapshot.callboxActive && !snapshot.callboxText.empty()) {
        float maxLineW = 0.0f;
        std::size_t lineStart = 0u;
        const std::size_t totalLen = snapshot.callboxText.size();
        for (std::size_t i = 0u; i <= totalLen; ++i) {
            if (i == totalLen || snapshot.callboxText[i] == '\n') {
                std::size_t lineEnd = i;
                if (lineEnd > lineStart && snapshot.callboxText[lineEnd - 1u] == '\r') {
                    --lineEnd;
                }
                const std::string line = snapshot.callboxText.substr(lineStart, lineEnd - lineStart);
                maxLineW = std::max(maxLineW, config.font.measureTextWidth(line));
                ++cbLineCount;
                lineStart = i + 1u;
            }
        }
        const float neededW = maxLineW + 16.0f;
        if (neededW > callboxBgRect.w) {
            const float maxAvailW = std::max(callboxBgRect.w, w - callboxBgRect.x);
            callboxBgRect.w = clampToFloat(std::min(neededW, maxAvailW));
        }
        if (cbLineCount > 1u) {
            const float lineH = (safeLineSpacing > 0.0f) ? safeLineSpacing : 14.0f;
            const float neededH = static_cast<float>(cbLineCount) * lineH + 6.0f;
            if (neededH > callboxBgRect.h) {
                const float anchorBottom = layout.anchors.hudCallbox.bottom();
                const float newH = clampToFloat(std::min(neededH, anchorBottom));
                callboxBgRect.y = clampToFloat(std::max(0.0f, anchorBottom - newH));
                callboxBgRect.h = newH;
            }
        }
    }

    // Authentic bottom-center HUD strips flanking the circular half-dial compass:
    //   Left strip:  dark green translucent backing, red '+' health cross far left,
    //                segmented bright green health bars.
    //   Right strip: dark green translucent backing, segmented red/yellow/green bars,
    //                yellow bullet/ammo icon, and numeric ammo count far right.
    const double stripH = 26.0 * hudScale;
    const double stripY = std::max(0.0, static_cast<double>(h) - stripH - 4.0 * hudScale);
    const double iconSize = 18.0 * hudScale;
    const double iconY = stripY + (stripH - iconSize) * 0.5;
    const double healthBarW = 112.0 * hudScale;
    const double statusBarW = 112.0 * hudScale;
    const double leftStripW = iconSize + 6.0 * hudScale + healthBarW + 10.0 * hudScale;
    const double gapToCompass = compassDiaD * 0.42;
    const double leftStripX = std::max(0.0, compassCx - gapToCompass - leftStripW);
    const double healthBarX = leftStripX + iconSize + 6.0 * hudScale;
    const double rightStripX = compassCx + gapToCompass;

    const float healthFrac =
        (std::isfinite(snapshot.vitals.maxHealth) && snapshot.vitals.maxHealth > 0.0f)
            ? clampf(snapshot.vitals.health / snapshot.vitals.maxHealth, 0.0f, 1.0f)
            : 0.0f;
    const float staminaFrac =
        (std::isfinite(snapshot.vitals.maxStamina) && snapshot.vitals.maxStamina > 0.0f)
            ? clampf(snapshot.vitals.stamina / snapshot.vitals.maxStamina, 0.0f, 1.0f)
            : 0.0f;

    HudSpriteCommand healthIcon;
    healthIcon.id = "hud_health_icon";
    healthIcon.textureStem = "hud_icon_health";
    healthIcon.rect = {clampToFloat(leftStripX + 3.0 * hudScale), clampToFloat(iconY),
                       clampToFloat(iconSize), clampToFloat(iconSize)};
    healthIcon.layer = 5;
    layout.sprites.push_back(std::move(healthIcon));

    HudSpriteCommand healthBg;
    healthBg.id = "hud_health_bar_bg";
    healthBg.textureStem = hudBarSpriteStem(HudBarState::Empty, false);
    healthBg.rect = {clampToFloat(healthBarX), clampToFloat(stripY),
                     clampToFloat(healthBarW), clampToFloat(stripH)};
    healthBg.tint = {32, 128, 32, 200};
    healthBg.layer = 2;
    layout.sprites.push_back(std::move(healthBg));

    HudSpriteCommand healthFill;
    healthFill.id = "hud_health_bar_fill";
    healthFill.textureStem = hudBarSpriteStem(HudBarState::Full, false);
    healthFill.rect = {clampToFloat(healthBarX), clampToFloat(stripY),
                       clampToFloat(healthBarW * static_cast<double>(healthFrac)), clampToFloat(stripH)};
    healthFill.uvOffsetU = 0.0f;
    healthFill.uvWidth = healthFrac;
    healthFill.fillFraction = healthFrac;
    healthFill.tint = {80, 255, 80, 255};
    healthFill.layer = 3;
    layout.sprites.push_back(std::move(healthFill));

    // Horizontally mirror the right-hand bar symmetrically to the left-hand health bar
    // (uvOffsetU 1 -> 0) so the curved taper hugs the RIGHT curve of the bottom-center
    // compass and the full-height flat segments sit on the outer right beside the bullet icon.
    HudSpriteCommand staminaBg;
    staminaBg.id = "hud_stamina_bar_bg";
    staminaBg.textureStem = hudBarSpriteStem(HudBarState::Empty, false);
    staminaBg.rect = {clampToFloat(rightStripX), clampToFloat(stripY),
                      clampToFloat(statusBarW), clampToFloat(stripH)};
    staminaBg.uvOffsetU = 1.0f;
    staminaBg.uvWidth = -1.0f;
    staminaBg.tint = {32, 128, 32, 200};
    staminaBg.layer = 2;
    layout.sprites.push_back(std::move(staminaBg));

    // Keep hud_stamina_bar_fill ID with exact proportional |uvWidth|/fillFraction,
    // mirrored horizontally and outer-anchored beside the bullet icon so draining
    // pulls back toward the outer right symmetrically to the left-hand health bar,
    // while layering red (left/compass) -> yellow (mid) -> green (right/bullet).
    {
        const double segFill = static_cast<double>(staminaFrac);
        const double fillLeftX = rightStripX + statusBarW * (1.0 - segFill);
        HudSpriteCommand staminaFill;
        staminaFill.id = "hud_stamina_bar_fill";
        staminaFill.textureStem = hudBarSpriteStem(
            staminaFrac > 0.0f ? HudBarState::Full : HudBarState::Empty, false);
        staminaFill.rect = {clampToFloat(fillLeftX), clampToFloat(stripY),
                            clampToFloat(statusBarW * segFill), clampToFloat(stripH)};
        staminaFill.uvOffsetU = staminaFrac;
        staminaFill.uvWidth = -staminaFrac;
        staminaFill.fillFraction = staminaFrac;
        staminaFill.tint = (staminaFrac < 0.34f)
                               ? HudColorRgba{255, 64, 64, 255}
                               : ((staminaFrac < 0.67f)
                                      ? HudColorRgba{255, 220, 48, 255}
                                      : HudColorRgba{80, 255, 80, 255});
        staminaFill.layer = 3;
        layout.sprites.push_back(std::move(staminaFill));

        // Authentic tri-color overlay segments matching red (left/compass) -> yellow (mid)
        // -> green (right/bullet), sampled with mirrored UVs (u = 1 - t).
        if (staminaFrac > 0.0f) {
            struct SegDef { float t0; float t1; HudColorRgba color; const char* id; };
            static constexpr std::array<SegDef, 3> kSegs = {{
                {0.0f, 0.333f, {255, 64, 64, 255}, "hud_status_seg_red"},
                {0.333f, 0.667f, {255, 220, 48, 255}, "hud_status_seg_yellow"},
                {0.667f, 1.0f, {80, 255, 80, 255}, "hud_status_seg_green"},
            }};
            const float activeStart = 1.0f - staminaFrac;
            for (const auto& sg : kSegs) {
                if (sg.t1 <= activeStart) continue;
                const float clipStart = std::max(sg.t0, activeStart);
                const float clipEnd = sg.t1;
                const float segSpan = clipEnd - clipStart;
                if (segSpan <= 0.0f) continue;
                HudSpriteCommand segCmd;
                segCmd.id = sg.id;
                segCmd.textureStem = hudBarSpriteStem(HudBarState::Full, false);
                segCmd.rect = {clampToFloat(rightStripX + statusBarW * static_cast<double>(clipStart)),
                               clampToFloat(stripY),
                               clampToFloat(statusBarW * static_cast<double>(segSpan)),
                               clampToFloat(stripH)};
                segCmd.uvOffsetU = 1.0f - clipStart;
                segCmd.uvWidth = -segSpan;
                segCmd.fillFraction = segSpan;
                segCmd.tint = sg.color;
                segCmd.layer = 4;
                layout.sprites.push_back(std::move(segCmd));
            }
        }
    }

    // Cover scent indicator if active.
    if (snapshot.vitals.coverScentActive) {
        HudSpriteCommand scent;
        scent.id = "hud_cover_scent";
        scent.textureStem = "cover_scent";
        const double scentSz = 22.0 * hudScale;
        scent.rect = {clampToFloat(leftStripX),
                      clampToFloat(std::max(0.0, stripY - scentSz - 4.0 * hudScale)),
                      clampToFloat(scentSz), clampToFloat(scentSz)};
        scent.fillFraction = clampf(snapshot.vitals.coverScentRemaining, 0.0f, 1.0f);
        scent.layer = 4;
        layout.sprites.push_back(std::move(scent));
    }

    // Wind indicator (cl_showwind). Place beneath the TSU radar disc when shown
    // so it never collides with top-center hud_compass_strip on narrow viewports
    // such as 640x480.
    if (config.clShowWind) {
        const float windSpeedMps =
            (std::isfinite(snapshot.vitals.windSpeedMps) && snapshot.vitals.windSpeedMps > 0.0f)
                ? snapshot.vitals.windSpeedMps
                : 0.0f;
        char buf[128];
        std::snprintf(buf, sizeof(buf), "WIND %.0f DEG\n%.1f MPH (%.1f MPS)",
                      static_cast<double>(normalizeAngleDeg(snapshot.vitals.windDirDeg)),
                      static_cast<double>(mpsToMph(windSpeedMps)),
                      static_cast<double>(windSpeedMps));
        HudTextCommand windText;
        windText.id = "hud_wind";
        windText.text = buf;
        windText.x = margin;
        windText.y = config.showRadarDisc
                         ? clampToFloat(radarBottomY + 6.0)
                         : margin;
        layout.texts.push_back(std::move(windText));
    }

    // Right-hand ammo indicator sitting directly beside the right-hand segmented strip,
    // gated by SDECrosshair::vtable[2] (0x00441116) "showweapon" rule.
    const bool showWeapon = crosshairShowsWeapon(
        snapshot.reticleMode == ReticleMode::Binoculars,
        snapshot.reticleMode == ReticleMode::Scope);
    const double ammoIconSizeD = 18.0 * hudScale;
    const double ammoIconX = rightStripX + statusBarW + 6.0 * hudScale;
    const double ammoIconY = stripY + (stripH - ammoIconSizeD) * 0.5;
    const float ammoRight = w - margin;
    const float ammoY = clampToFloat(ammoIconY);
    double eqY = stripY - static_cast<double>(safeLineSpacing) - 18.0 * hudScale;
    if (showWeapon) {
        // cl_lgunimage (VA 0x005EEE24) toggles the HUD weapon/ammo image.
        // PLACEHOLDER: pending PrimalPrey.exe parity for exact weapon image placement.
        if (config.clLgunImage) {
            HudSpriteCommand ammoIcon;
            ammoIcon.id = "hud_ammo_icon";
            ammoIcon.textureStem = ammoIconSpriteStem(snapshot.weapon.ammoIcon);
            ammoIcon.rect = {clampToFloat(ammoIconX), clampToFloat(ammoIconY),
                             clampToFloat(ammoIconSizeD), clampToFloat(ammoIconSizeD)};
            ammoIcon.tint = {255, 220, 64, 255};
            ammoIcon.layer = 5;
            layout.sprites.push_back(std::move(ammoIcon));
        }

        // Place numeric ammo digits immediately right of the yellow bullet/ammo icon.
        const int clampedAmmo = std::max(0, snapshot.weapon.ammoInMag);
        const float digitW = clampToFloat(13.0 * hudScale);
        const float digitH = clampToFloat(19.0 * hudScale);
        const float digitSpacing = clampToFloat(1.0 * hudScale);
        const float digitsStartX = clampToFloat(ammoIconX + ammoIconSizeD + 3.0 * hudScale);
        const float digitsY = clampToFloat(stripY + (stripH - static_cast<double>(digitH)) * 0.5);
        auto digits = layoutNumericDigits(
            clampedAmmo,
            digitsStartX,
            digitsY,
            digitW,
            digitH,
            digitSpacing,
            "hud_ammo_digit");
        for (auto& d : digits) {
            layout.sprites.push_back(std::move(d));
        }

        if (config.clAmmoString) {
            HudTextCommand ammoText;
            ammoText.id = "hud_ammo_text";
            if (snapshot.weapon.reloading) {
                const int pct = static_cast<int>(clampf(snapshot.weapon.reloadProgress, 0.0f, 1.0f) * 100.0f);
                ammoText.text = snapshot.weapon.name + " RELOAD " + std::to_string(pct) + "%";
            } else {
                ammoText.text = snapshot.weapon.name + " " +
                                std::to_string(std::max(0, snapshot.weapon.ammoInMag)) + "/" +
                                std::to_string(std::max(0, snapshot.weapon.ammoReserve));
            }
            const float textW = config.font.measureTextWidth(ammoText.text);
            ammoText.x = clampToFloat(static_cast<double>(ammoRight) - static_cast<double>(textW));
            double ammoTextY = static_cast<double>(ammoY) - static_cast<double>(safeLineSpacing) - 4.0;
            if (snapshot.callboxActive &&
                ammoText.x < callboxBgRect.right() + 6.0f &&
                ammoTextY < static_cast<double>(callboxBgRect.bottom()) + 4.0 &&
                ammoTextY + static_cast<double>(safeGlyphHeight) > static_cast<double>(callboxBgRect.y) - 6.0) {
                ammoTextY = std::max(0.0, static_cast<double>(callboxBgRect.y) -
                                            static_cast<double>(safeGlyphHeight) - 6.0);
                eqY = std::min(eqY, ammoTextY - static_cast<double>(safeLineSpacing));
            }
            ammoText.y = clampToFloat(ammoTextY);
            layout.texts.push_back(std::move(ammoText));
        }
    }

    // Equipment slot badges stacked above bottom-right corner.
    for (const auto& eq : snapshot.equipment) {
        if (!eq.equipped) continue;
        HudTextCommand eqText;
        eqText.id = "hud_equip_" + std::to_string(eq.slotIndex);
        eqText.text = eq.active ? ("[" + eq.name + "]") : eq.name;
        const float tw = config.font.measureTextWidth(eqText.text);
        eqText.x = clampToFloat(static_cast<double>(ammoRight) - static_cast<double>(tw));
        if (snapshot.callboxActive &&
            eqText.x < callboxBgRect.right() + 6.0f &&
            eqY + static_cast<double>(safeGlyphHeight) > static_cast<double>(callboxBgRect.y) - 6.0) {
            eqY = std::max(0.0, static_cast<double>(callboxBgRect.y) -
                                    static_cast<double>(safeGlyphHeight) - 6.0);
        }
        eqText.y = clampToFloat(eqY);
        eqText.color = eq.active ? HudColorRgba{120, 255, 120, 255}
                                 : HudColorRgba{220, 220, 220, 255};
        layout.texts.push_back(std::move(eqText));
        eqY -= static_cast<double>(safeLineSpacing);
    }

    // Callbox widget anchored to screens.scr:hudcallbox (0x005F18E4 / 0x005F1A00).
    if (snapshot.callboxActive) {
        HudSpriteCommand cbBg;
        cbBg.id = "hud_callbox_bg";
        cbBg.textureStem = hudBarSpriteStem(HudBarState::Empty, true);
        cbBg.rect = callboxBgRect;
        const float cbBgY = cbBg.rect.y;
        const float cbBgCenterY = cbBg.rect.centerY();
        // Preserve authentic Topaz hud_bar_solid_empty artwork instead of crushing it to a dark pill.
        cbBg.tint = {255, 255, 255, 180};
        cbBg.layer = 2;
        layout.sprites.push_back(std::move(cbBg));

        if (!snapshot.callboxText.empty()) {
            HudTextCommand cbText;
            cbText.id = "hud_callbox_text";
            cbText.text = snapshot.callboxText;
            cbText.x = clampToFloat(static_cast<double>(layout.anchors.hudCallbox.x) + 8.0);
            if (cbLineCount > 1u) {
                const double lineH = (safeLineSpacing > 0.0f) ? static_cast<double>(safeLineSpacing) : 14.0;
                const double totalTextH = static_cast<double>(cbLineCount) * lineH;
                cbText.y = clampToFloat(std::max(static_cast<double>(cbBgY),
                                                 static_cast<double>(cbBgCenterY) - totalTextH * 0.5));
            } else {
                cbText.y = clampToFloat(static_cast<double>(layout.anchors.hudCallbox.centerY()) - static_cast<double>(safeGlyphHeight) * 0.5);
            }
            cbText.color = {200, 255, 200, 255};
            layout.texts.push_back(std::move(cbText));
        }
    }

    // Mission timer widget anchored to screens.scr:hudtime (0x005F5418 / 0x005F563C).
    if (snapshot.showHudTime) {
        const float clampedSec =
            (std::isfinite(snapshot.missionTimeSeconds) && snapshot.missionTimeSeconds > 0.0f)
                ? std::min(snapshot.missionTimeSeconds, 359999.0f)
                : 0.0f;
        const int totalSec = static_cast<int>(clampedSec);
        const int mins = totalSec / 60;
        const int secs = totalSec % 60;
        char tbuf[32];
        std::snprintf(tbuf, sizeof(tbuf), "%02d:%02d", mins, secs);
        HudTextCommand timeText;
        timeText.id = "hud_time";
        timeText.text = tbuf;
        const float tw = config.font.measureTextWidth(timeText.text);
        timeText.x = clampToFloat(static_cast<double>(layout.anchors.hudTime.centerX()) - static_cast<double>(tw) * 0.5);
        timeText.y = clampToFloat(static_cast<double>(layout.anchors.hudTime.centerY()) - static_cast<double>(safeGlyphHeight) * 0.5);
        layout.texts.push_back(std::move(timeText));
    }

    // Binoculars/scope target telemetry anchored to screens.scr:hiresbinoc / lowresbinoc
    // (0x005F16B8 / 0x005F16E4).
    if (snapshot.binocTarget.active) {
        HudSpriteCommand bg;
        bg.id = "hud_binoc_bg";
        bg.textureStem = hudBarSpriteStem(HudBarState::Empty, true);
        bg.rect = layout.anchors.binocInfo;
        // Preserve authentic Topaz hud_bar_solid_empty artwork instead of crushing it to a dark pill.
        bg.tint = {255, 255, 255, 170};
        bg.layer = 4;
        layout.sprites.push_back(std::move(bg));

        const std::string& label = snapshot.binocTarget.targetName.empty()
                                       ? std::string("TARGET")
                                       : snapshot.binocTarget.targetName;
        HudTextCommand nameText;
        nameText.id = "hud_binoc_target";
        nameText.text = label;
        const float nameW = config.font.measureTextWidth(nameText.text);
        nameText.x = clampToFloat(static_cast<double>(layout.anchors.binocInfo.centerX()) - static_cast<double>(nameW) * 0.5);
        nameText.y = clampToFloat(static_cast<double>(layout.anchors.binocInfo.y) + 8.0);
        nameText.color = {140, 255, 140, 255};
        nameText.layer = 11;
        layout.texts.push_back(std::move(nameText));

        const float safeDist = (std::isfinite(snapshot.binocTarget.distanceMeters) &&
                                snapshot.binocTarget.distanceMeters > 0.0f)
                                   ? snapshot.binocTarget.distanceMeters
                                   : 0.0f;
        const float safeZoom = (std::isfinite(snapshot.binocTarget.zoomFactor) &&
                                snapshot.binocTarget.zoomFactor > 1.0f)
                                   ? snapshot.binocTarget.zoomFactor
                                   : 1.0f;
        char rbuf[128];
        std::snprintf(rbuf, sizeof(rbuf), "%.0fm  %.0f DEG  %.1fx",
                      static_cast<double>(safeDist),
                      static_cast<double>(normalizeAngleDeg(snapshot.binocTarget.bearingDeg)),
                      static_cast<double>(safeZoom));
        HudTextCommand rangeText;
        rangeText.id = "hud_binoc_range";
        rangeText.text = rbuf;
        const float rangeW = config.font.measureTextWidth(rangeText.text);
        rangeText.x = clampToFloat(static_cast<double>(layout.anchors.binocInfo.centerX()) - static_cast<double>(rangeW) * 0.5);
        rangeText.y = clampToFloat(static_cast<double>(layout.anchors.binocInfo.y) + 8.0 + static_cast<double>(safeLineSpacing));
        rangeText.color = {200, 255, 200, 255};
        rangeText.layer = 11;
        layout.texts.push_back(std::move(rangeText));
    }

    // Area Limitations readout matching PrimalPrey.exe VA 0x005F331C.
    if (snapshot.areaLimitations.valid) {
        char abuf[96];
        std::snprintf(abuf, sizeof(abuf),
                      "Area Limitations: Vision:%.0f%% Scent:%.0f%% Sound:%.0f%%",
                      static_cast<double>(clampf(snapshot.areaLimitations.visionPct, 0.0f, 100.0f)),
                      static_cast<double>(clampf(snapshot.areaLimitations.scentPct, 0.0f, 100.0f)),
                      static_cast<double>(clampf(snapshot.areaLimitations.soundPct, 0.0f, 100.0f)));
        HudTextCommand areaText;
        areaText.id = "hud_area_limits";
        areaText.text = abuf;
        const float aw = config.font.measureTextWidth(areaText.text);
        areaText.x = clampToFloat((static_cast<double>(w) - static_cast<double>(aw)) * 0.5);
        // Keep area limits in the bottom margin strictly below screens.scr hudtime
        // (yb-50..yb-25) so it never collides with hudcallbox (0..200, yb-80..yb-60)
        // or the bottom-left vitals stack on 640x480 / 1024x768 viewports.
        const double belowTimeY = std::max(
            static_cast<double>(layout.anchors.hudTime.bottom()) + 4.0,
            static_cast<double>(h) - static_cast<double>(safeLineSpacing) - 4.0);
        const double maxVisibleY = std::max(
            0.0,
            static_cast<double>(h) - static_cast<double>(safeGlyphHeight) - 2.0);
        areaText.y = clampToFloat(std::min(belowTimeY, maxVisibleY));
        areaText.color = {240, 220, 140, 255};
        layout.texts.push_back(std::move(areaText));
    }

    return layout;
}

std::string HudSpriteCatalog::normalizeStxStem(std::string_view filenameOrStem) {
    std::string s = std::filesystem::path(filenameOrStem).stem().string();
    s = normalizeAsciiLower(s);
    const std::size_t dash = s.find('-');
    if (dash != std::string::npos && dash > 0 && dash + 1 < s.size()) {
        bool allDigits = true;
        for (std::size_t i = 0; i < dash; ++i) {
            if (s[i] < '0' || s[i] > '9') {
                allDigits = false;
                break;
            }
        }
        if (allDigits) {
            s = s.substr(dash + 1);
        }
    }
    return s;
}

bool HudSpriteCatalog::loadDirectory(const std::filesystem::path& stxDir,
                                     std::vector<std::string>* errors) {
    byStem_.clear();
    std::error_code ec;
    if (!std::filesystem::is_directory(stxDir, ec)) {
        if (errors) errors->push_back("not a directory: " + stxDir.string());
        return false;
    }

    std::vector<std::filesystem::path> paths;
    for (const auto& entry : std::filesystem::recursive_directory_iterator(
             stxDir, std::filesystem::directory_options::skip_permission_denied, ec)) {
        if (ec) break;
        std::error_code entryEc;
        const bool isFile = entry.is_regular_file(entryEc);
        if (entryEc || !isFile) continue;
        const bool isLink = entry.is_symlink(entryEc);
        if (entryEc || isLink) continue;
        if (normalizeAsciiLower(entry.path().extension().string()) == ".stx") {
            paths.push_back(entry.path());
        }
    }
    std::sort(paths.begin(), paths.end());

    bool ok = true;
    for (const auto& path : paths) {
        try {
            Reader reader(path);
            StexTexture tex(reader);
            HudSpriteMeta meta;
            meta.filename = path.filename().string();
            meta.stem = normalizeStxStem(meta.filename);
            meta.width = tex.width;
            meta.height = tex.height;
            meta.regionCount = tex.regions.size();
            meta.hasAlphaMask = tex.hasAlphaMask();
            byStem_[meta.stem] = std::move(meta);
        } catch (const std::exception& ex) {
            ok = false;
            if (errors) {
                errors->push_back(path.filename().string() + ": " + ex.what());
            }
        }
    }
    return ok;
}

void HudSpriteCatalog::addEntry(HudSpriteMeta meta) {
    if (meta.stem.empty() && !meta.filename.empty()) {
        meta.stem = normalizeStxStem(meta.filename);
    } else {
        meta.stem = normalizeStxStem(meta.stem);
    }
    if (!meta.stem.empty()) {
        byStem_[meta.stem] = std::move(meta);
    }
}

const HudSpriteMeta* HudSpriteCatalog::find(std::string_view stem) const {
    auto it = byStem_.find(normalizeStxStem(stem));
    if (it == byStem_.end()) return nullptr;
    return &it->second;
}

bool HudSpriteCatalog::deriveDigitFontMetrics(BitmapFontMetrics& out,
                                              float displayScale) const noexcept {
    const float scale =
        (std::isfinite(displayScale) && displayScale > 0.0f) ? displayScale : 1.0f;
    std::uint32_t maxW = 0;
    std::uint32_t maxH = 0;
    std::size_t found = 0;
    for (int d = 0; d <= 9; ++d) {
        const HudSpriteMeta* m = find(hudDigitSpriteStem(d));
        if (!m || m->width == 0 || m->height == 0) continue;
        maxW = std::max(maxW, m->width);
        maxH = std::max(maxH, m->height);
        ++found;
    }
    if (found == 0) return false;
    const double maxF = static_cast<double>(std::numeric_limits<float>::max());
    const double dScale = static_cast<double>(scale);
    const double scaledW = std::min(static_cast<double>(maxW) * dScale, maxF);
    const double scaledH = std::min(static_cast<double>(maxH) * dScale, maxF);
    const double lineSp = std::min(scaledH + 2.0, maxF);
    out.glyphWidth = static_cast<float>(scaledW);
    out.glyphHeight = static_cast<float>(scaledH);
    out.advanceX = static_cast<float>(scaledW);
    out.lineSpacing = static_cast<float>(lineSp);
    return true;
}

} // namespace pp::hud
