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

    // Scale from the 640x480 authored resolution so the reticle stays crisp
    // and proportional across 640x480, 1024x768, 1280x720, 1920x1080, etc.
    const double uiScale =
        (safeW > 0.0 && safeH > 0.0)
            ? std::clamp(std::min(safeW / 640.0, safeH / 480.0), 0.75, 4.0)
            : 1.0;

    // Preserve authentic colors for the green 3-prong reticle (crosshair_green
    // + crosshair_a.jpg contains both the green prongs and the thin dark ring).
    HudColorRgba tint{255, 255, 255, 255};
    if (color == ReticleColor::Red) tint = {255, 72, 72, 255};

    double size = (32.0 + spread * 2.0) * uiScale;
    if (mode == ReticleMode::Scope) {
        size = std::min(safeW, safeH) * 0.72;
    } else if (mode == ReticleMode::Binoculars) {
        size = std::min(safeW, safeH) * 0.85;
    } else if (mode == ReticleMode::Indicator) {
        size = (48.0 + spread * 2.0) * uiScale;
    }
    const float sizeF = clampToFloat(size);

    HudSpriteCommand primary;
    primary.id = "reticle_primary";
    primary.textureStem = reticleSpriteStem(mode, color);
    primary.rect = {clampToFloat(cx - size * 0.5), clampToFloat(cy - size * 0.5), sizeF, sizeF};
    primary.tint = tint;
    // Use AlphaBlend for Default reticle so the thin dark ring in
    // crosshair_green / crosshair_a.jpg is preserved instead of washed out by
    // Additive blending.
    primary.blend = (mode == ReticleMode::Default || mode == ReticleMode::Indicator)
                        ? CrosshairBlendMode::AlphaBlend
                        : CrosshairBlendMode::Modulate2X;
    primary.layer = 5;
    layout.sprites.push_back(std::move(primary));

    if (mode == ReticleMode::Indicator) {
        const double ringSize = size + 16.0 * uiScale;
        const float ringSizeF = clampToFloat(ringSize);
        HudSpriteCommand ring;
        ring.id = "reticle_indicator_ring";
        ring.textureStem = (color == ReticleColor::Red) ? "crosshair_red" : "crosshair_green";
        ring.rect = {clampToFloat(cx - ringSize * 0.5), clampToFloat(cy - ringSize * 0.5), ringSizeF, ringSizeF};
        ring.tint = tint;
        ring.blend = CrosshairBlendMode::AlphaBlend;
        ring.layer = 4;
        layout.sprites.push_back(std::move(ring));
    }

    // Do not overlay a shrunken 4px duplicate of crosshair_green on the default
    // reticle — crosshair_green already IS the clean 3-prong reticle with ring.
    if (mode != ReticleMode::Default) {
        const double dotSize = 4.0 * uiScale;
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
    // With the compass anchored at bottom-center, place binoculars/scope
    // target telemetry cleanly near the top-center of the viewport.
    anchors.binocHighRes = (w >= 800.0); // PLACEHOLDER: pending PrimalPrey.exe parity
    const double binocW = anchors.binocHighRes
                              ? std::min(280.0, w * 0.32)
                              : std::min(220.0, w * 0.38); // PLACEHOLDER: pending PrimalPrey.exe parity
    const double binocH = anchors.binocHighRes ? 56.0 : 44.0; // PLACEHOLDER: pending PrimalPrey.exe parity
    anchors.binocInfo = {clampToFloat(w * 0.5 - binocW * 0.5),
                         clampToFloat(m),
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

    // Scale all compact bottom-center HUD elements from the authored 640x480
    // layout to the active viewport resolution.
    const double uiScale =
        (w > 0.0f && h > 0.0f)
            ? std::clamp(std::min(static_cast<double>(w) / 640.0,
                                  static_cast<double>(h) / 480.0),
                         0.75, 4.0)
            : 1.0;

    // Bottom-center half-dial compass (hud_compass.stx / compass.jpg + compass_a.jpg).
    // Proportions measured from Clint's original Primal Prey GUI screenshot
    // (1024x768) and expressed in 640x480 units, scaled by uiScale:
    //   compass diameter 123 px -> 76.9; compass center 20.5 px BELOW the
    //   bottom edge -> +16.6 (smaller and lower than the old 96 / -3.84).
    //   Clint follow-up (Dec 22 8:53 AM CT): nudged up to +7.0 so the top
    //   caret "^" sits centered in the gap between the narrow inner bar tips.
    // The top semicircle and cardinal direction/arrow (e.g. N/E/S/W) sit
    // centered between the left health strip and right ammo/status strip.
    constexpr double kCompassDia640 = 63.1;
    constexpr double kCompassCenterBelowBottom640 = 10.8;
    const double compassDiaD = kCompassDia640 * uiScale;
    const double compassRadD = compassDiaD * 0.5;
    const double compassCx = static_cast<double>(w) * 0.5;
    const double compassCy =
        static_cast<double>(h) + kCompassCenterBelowBottom640 * uiScale;
    const double compassXD = compassCx - compassRadD;
    const double compassYD = compassCy - compassRadD;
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

        // tsu_blip_* art belongs to the M map/radar tool; keep the default
        // bottom-center half-dial compass clean when the radar disc is closed.
        if (config.showRadarDisc && p.visibleOnCompassStrip) {
            const double blipSizeD = 8.0 * uiScale;
            const float blipSize = clampToFloat(blipSizeD);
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

    // Bottom-center compact authentic HUD strips flanking the half-dial compass:
    //   LEFT of compass:  dark green translucent strip with red '+' cross on
    //                     the far left + segmented bright green health bars
    //                     (curved right edge hugs the left side of the compass).
    //   RIGHT of compass: dark green translucent strip with mirrored segmented
    //                     bars (curved left edge hugs the right side of the
    //                     compass) + yellow bullet icon + yellow numeric ammo
    //                     count on the far right.
    // Health/ammo bar geometry from the same original screenshot (1024x768 ->
    // 640x480): bars sprite rect 246.8x66.0 px, top 62 px above the bottom
    // edge; left bar right edge 4.4 px left of center, right (mirrored) bar
    // left edge 4.7 px right of center. The enlarged bars' curved inner
    // tapers run concentric with the compass ring outer edge.
    // Clint follow-up: both bars moved 3.5 units further out (7.54 / 8.19)
    // so health and ammo sit a little further apart.
    constexpr double kBarW640 = 153.1;
    constexpr double kBarH640 = 37.1;
    constexpr double kBarTopAboveBottom640 = 37.0;
    constexpr double kLeftBarInnerFromCenter640 = 5.85;
    constexpr double kRightBarInnerFromCenter640 = 5.85;
    const double barW = kBarW640 * uiScale;
    const double barH = kBarH640 * uiScale;
    const double barTop =
        static_cast<double>(h) - kBarTopAboveBottom640 * uiScale;
    // strip band == bar rect (icons/digits are centered on the bar rect).
    const double stripH = barH;
    const double stripY = barTop;
    const double healthIconSize = barH * 0.68;
    const double healthIconGap = 6.0 * uiScale;
    // Original hud_icon_bullet/shell/tranq/battery art occupies the left half
    // of its 1:1 square cell (u ~ 0.05..0.42) while hud_icon_0..9 occupy the
    // right half (u ~ 0.48..0.90). Crop each to its occupied UV window and
    // match rect.w to rect.h * uvWidth so texels stay 1:1 with tight spacing.
    constexpr float kAmmoIconUvOffsetU = 0.02f;
    constexpr float kAmmoIconUvWidth = 0.44f;
    constexpr float kAmmoDigitUvOffsetU = 0.46f;
    constexpr float kAmmoDigitUvWidth = 0.48f;
    // Sized close to the ammo digits (0.64 * barH) so the authentic yellow bullet/shell/
    // tranq/battery icon reads clearly beside the count (was 0.44 * barH: a thin sliver).
    const double ammoIconSize = barH * 0.86;
    const double ammoIconW = ammoIconSize * static_cast<double>(kAmmoIconUvWidth);
    const double digitH = barH * 0.64;
    const double digitW = digitH * static_cast<double>(kAmmoDigitUvWidth);
    const double digitSpacing = 1.0 * uiScale;
    const double ammoGap = 3.0 * uiScale;

    // Anchor the left & right strips so their curved inner tapers follow the
    // outer arc of the compass ring (concentric, original-game spacing).
    const double leftBarRight = compassCx - kLeftBarInnerFromCenter640 * uiScale;
    const double leftBarX = leftBarRight - barW;
    const double healthIconX = leftBarX - healthIconGap - healthIconSize;
    const double rightBarX = compassCx + kRightBarInnerFromCenter640 * uiScale;
    const double rightBarRight = rightBarX + barW;

    const float healthFrac =
        (std::isfinite(snapshot.vitals.maxHealth) && snapshot.vitals.maxHealth > 0.0f)
            ? clampf(snapshot.vitals.health / snapshot.vitals.maxHealth, 0.0f, 1.0f)
            : 0.0f;
    // Right bar (bar_right_10..100) is bound in original binary to
    // activeWeapon->vt[6]() (0x0045F194): discrete ammo [this+0x170] when
    // [this+0x174]==1, or quantized weapon charge [this+0x138]*10.0f otherwise.
    // Normalize ammoInMag/maxMag when magazine capacity is known so firing
    // drains the mirrored RYG strip symmetrically; fall back to stamina ratio
    // only for callers that leave weapon.maxMag == 0.
    const float staminaFrac =
        snapshot.weapon.chargeMode
            ? (std::isfinite(snapshot.weapon.charge)
                   ? clampf(snapshot.weapon.charge, 0.0f, 1.0f)
                   : 0.0f)
            : ((snapshot.weapon.maxMag > 0)
                   ? clampf(static_cast<float>(std::max(0, snapshot.weapon.ammoInMag)) /
                                static_cast<float>(snapshot.weapon.maxMag),
                            0.0f, 1.0f)
                   : ((std::isfinite(snapshot.vitals.maxStamina) && snapshot.vitals.maxStamina > 0.0f)
                          ? clampf(snapshot.vitals.stamina / snapshot.vitals.maxStamina, 0.0f, 1.0f)
                          : 0.0f));

    // Left strip: dark green translucent backing behind the red '+' cross,
    // meeting the segmented health bar flush so the left HUD is one strip.
    // Original bars_a.jpg (256x128) has its opaque green band at rows [17, 111)
    // (top = 17/128, height = 94/128, center = 0.5). Match both backing strips
    // to those exact ratios so top/bottom edges line up pixel-for-pixel.
    constexpr double kBarStripTopFrac = 17.0 / 128.0;
    constexpr double kBarStripHeightFrac = 94.0 / 128.0;
    const double iconStripPadX = 4.0 * uiScale;
    const double iconStripBgY = barTop + barH * kBarStripTopFrac;
    const double iconStripBgH = barH * kBarStripHeightFrac;
    {
        HudSpriteCommand healthIconBg;
        healthIconBg.id = "hud_health_icon_bg";
        healthIconBg.textureStem = "hud_icon_back";
        healthIconBg.rect = {clampToFloat(healthIconX - iconStripPadX),
                             clampToFloat(iconStripBgY),
                             clampToFloat(leftBarX - (healthIconX - iconStripPadX)),
                             clampToFloat(iconStripBgH)};
        healthIconBg.tint = {255, 255, 255, 190};
        healthIconBg.layer = 2;
        layout.sprites.push_back(std::move(healthIconBg));
    }

    // Left strip: red '+' cross on the far left, centered inside the dark green backing strip.
    const double iconStripCenterY = iconStripBgY + iconStripBgH * 0.5;
    HudSpriteCommand healthIcon;
    healthIcon.id = "hud_health_icon";
    healthIcon.textureStem = "hud_icon_health";
    healthIcon.rect = {clampToFloat(healthIconX),
                       clampToFloat(iconStripCenterY - healthIconSize * 0.5),
                       clampToFloat(healthIconSize),
                       clampToFloat(healthIconSize)};
    healthIcon.tint = {255, 48, 48, 255};
    healthIcon.layer = 3;
    layout.sprites.push_back(std::move(healthIcon));

    // Measured exact vertical green divider centers in the authentic 1024x256 hud_bar_*.png /
    // 256x128 bars_*.jpg 1x10 grid textures. Splitting strictly at these divider UVs guarantees
    // every notch lands dead-center on a vertical green grid line with ZERO partial box slivers.
    constexpr int kHudBarSegments = 10;
    constexpr std::array<float, 11> kHudBarDividerU = {
        0.0f,
        109.0f / 1024.0f,
        210.0f / 1024.0f,
        309.5f / 1024.0f,
        411.0f / 1024.0f,
        511.5f / 1024.0f,
        612.5f / 1024.0f,
        713.0f / 1024.0f,
        813.5f / 1024.0f,
        914.0f / 1024.0f,
        1.0f,
    };

    // Exact PrimalPrey.exe bar_left_10..100 logic (VA 0x004407D0..0x00440C55):
    // segment k (0..9) is GREEN (hud_bar_full) iff healthFrac > k * 0.1, else RED (hud_bar_unavailable).
    // Emit strictly DISJOINT, NON-OVERLAPPING UV slices so the green wireframe outline is never
    // double-blended into a different shade of green between filled and lost sections.
    int filledHealthCols = 0;
    if (healthFrac >= 1.0f - 1.0e-4f) {
        filledHealthCols = kHudBarSegments;
    } else if (healthFrac > 1.0e-6f) {
        // Any real damage (e.g. Styracosaurus 150/2000 = 7.5% -> 92.5% HP) immediately drops
        // at least one discrete column so the red lost-health segment is visible right away.
        filledHealthCols = std::clamp(
            static_cast<int>(std::floor(healthFrac * static_cast<float>(kHudBarSegments) + 1.0e-4f)),
            1,
            kHudBarSegments - 1);
    }
    const float healthSplitU = kHudBarDividerU[static_cast<std::size_t>(filledHealthCols)];
    const float healthDiscreteFrac = static_cast<float>(filledHealthCols) / static_cast<float>(kHudBarSegments);

    HudSpriteCommand healthBg;
    healthBg.id = "hud_health_bar_bg";
    healthBg.textureStem = hudBarSpriteStem(HudBarState::Unavailable, false);
    healthBg.rect = {clampToFloat(leftBarX + barW * static_cast<double>(healthSplitU)),
                     clampToFloat(barTop),
                     clampToFloat(barW * static_cast<double>(1.0f - healthSplitU)),
                     clampToFloat(barH)};
    healthBg.uvOffsetU = healthSplitU;
    healthBg.uvWidth = 1.0f - healthSplitU;
    healthBg.tint = {255, 255, 255, 255};
    healthBg.layer = 2;
    layout.sprites.push_back(std::move(healthBg));

    HudSpriteCommand healthFill;
    healthFill.id = "hud_health_bar_fill";
    healthFill.textureStem = hudBarSpriteStem(HudBarState::Full, false);
    healthFill.rect = {clampToFloat(leftBarX), clampToFloat(barTop),
                       clampToFloat(barW * static_cast<double>(healthSplitU)), clampToFloat(barH)};
    healthFill.uvOffsetU = 0.0f;
    healthFill.uvWidth = healthSplitU;
    healthFill.fillFraction = healthDiscreteFrac;
    healthFill.tint = {255, 255, 255, 255};
    healthFill.layer = 3;
    layout.sprites.push_back(std::move(healthFill));

    // Right strip: exact PrimalPrey.exe bar_right_10..100 logic (VA 0x0044018A..0x0044079B),
    // mirrored horizontally (flipX=true so u=0 is outer-right and u=1 is inner-left near compass).
    // Strictly DISJOINT, NON-OVERLAPPING slices so the green outline stays uniform across all 10 columns.
    const bool useDiscreteMagSlots = (!snapshot.weapon.chargeMode && snapshot.weapon.maxMag > 0);

    if (useDiscreteMagSlots) {
        const int activeSlots = std::clamp(snapshot.weapon.maxMag, 1, kHudBarSegments);
        const int unavailSlots = kHudBarSegments - activeSlots;
        const int loadedSlots = (snapshot.weapon.maxMag <= kHudBarSegments)
            ? std::clamp(snapshot.weapon.ammoInMag, 0, activeSlots)
            : static_cast<int>(std::lround(
                  clampf(static_cast<float>(std::max(0, snapshot.weapon.ammoInMag)) /
                             static_cast<float>(snapshot.weapon.maxMag),
                         0.0f, 1.0f) *
                  static_cast<float>(kHudBarSegments)));
        const float uLoaded = kHudBarDividerU[static_cast<std::size_t>(loadedSlots)];
        const float uActive = kHudBarDividerU[static_cast<std::size_t>(activeSlots)];
        const float loadedDiscreteFrac = static_cast<float>(loadedSlots) / static_cast<float>(kHudBarSegments);
        const float unavailDiscreteFrac = static_cast<float>(unavailSlots) / static_cast<float>(kHudBarSegments);

        // Middle YELLOW slice [uLoaded, uActive]: spent active magazine slots (zero width when full mag).
        HudSpriteCommand staminaBg;
        staminaBg.id = "hud_stamina_bar_bg";
        staminaBg.textureStem = hudBarSpriteStem(HudBarState::Empty, false);
        staminaBg.rect = {clampToFloat(rightBarX + barW * (1.0 - static_cast<double>(uActive))),
                          clampToFloat(barTop),
                          clampToFloat(barW * static_cast<double>(uActive - uLoaded)),
                          clampToFloat(barH)};
        staminaBg.uvOffsetU = uLoaded;
        staminaBg.uvWidth = uActive - uLoaded;
        staminaBg.flipX = true;
        staminaBg.tint = {255, 255, 255, 255};
        staminaBg.layer = 2;
        layout.sprites.push_back(std::move(staminaBg));

        // Inner-left RED slice [uActive, 1.0]: unavailable magazine slots closest to compass.
        if (unavailSlots > 0) {
            HudSpriteCommand staminaUnavail;
            staminaUnavail.id = "hud_stamina_bar_unavail";
            staminaUnavail.textureStem = hudBarSpriteStem(HudBarState::Unavailable, false);
            staminaUnavail.rect = {clampToFloat(rightBarX),
                                   clampToFloat(barTop),
                                   clampToFloat(barW * static_cast<double>(1.0f - uActive)),
                                   clampToFloat(barH)};
            staminaUnavail.uvOffsetU = uActive;
            staminaUnavail.uvWidth = 1.0f - uActive;
            staminaUnavail.flipX = true;
            staminaUnavail.fillFraction = unavailDiscreteFrac;
            staminaUnavail.tint = {255, 255, 255, 255};
            staminaUnavail.layer = 3;
            layout.sprites.push_back(std::move(staminaUnavail));
        }

        // Outer-right GREEN slice [0.0, uLoaded]: remaining loaded rounds.
        HudSpriteCommand staminaFill;
        staminaFill.id = "hud_stamina_bar_fill";
        staminaFill.textureStem = hudBarSpriteStem(
            loadedSlots > 0 ? HudBarState::Full : HudBarState::Empty, false);
        staminaFill.rect = {clampToFloat(rightBarX + barW * (1.0 - static_cast<double>(uLoaded))),
                            clampToFloat(barTop),
                            clampToFloat(barW * static_cast<double>(uLoaded)),
                            clampToFloat(barH)};
        staminaFill.uvOffsetU = 0.0f;
        staminaFill.uvWidth = uLoaded;
        staminaFill.flipX = true;
        staminaFill.fillFraction = loadedDiscreteFrac;
        staminaFill.tint = {255, 255, 255, 255};
        staminaFill.layer = 4;
        layout.sprites.push_back(std::move(staminaFill));
    } else {
        // Solid battery/charge bar (chargeMode=true) or fallback stamina bar (maxMag=0):
        // also drawn as strictly DISJOINT slices so outline never double-blends.
        float splitU = staminaFrac;
        float reportedFrac = staminaFrac;
        if (!snapshot.weapon.chargeMode) {
            int filledCols = 0;
            for (int k = 0; k < kHudBarSegments; ++k) {
                if (staminaFrac > static_cast<float>(k) * 0.1f + 1.0e-6f) {
                    filledCols = k + 1;
                }
            }
            splitU = kHudBarDividerU[static_cast<std::size_t>(filledCols)];
            reportedFrac = static_cast<float>(filledCols) / static_cast<float>(kHudBarSegments);
        }

        // Match original Primal Prey energy bar direction (verified in report_20261231_145328):
        // depleted YELLOW sits on the LEFT (next to compass), remaining GREEN sits on the RIGHT (next to battery).
        HudSpriteCommand staminaBg;
        staminaBg.id = "hud_stamina_bar_bg";
        staminaBg.textureStem = hudBarSpriteStem(HudBarState::Empty, snapshot.weapon.chargeMode);
        staminaBg.rect = {clampToFloat(rightBarX),
                          clampToFloat(barTop),
                          clampToFloat(barW * static_cast<double>(1.0f - splitU)),
                          clampToFloat(barH)};
        staminaBg.uvOffsetU = splitU;
        staminaBg.uvWidth = 1.0f - splitU;
        staminaBg.flipX = true;
        staminaBg.tint = {255, 255, 255, 255};
        staminaBg.layer = 2;
        layout.sprites.push_back(std::move(staminaBg));

        HudSpriteCommand staminaFill;
        staminaFill.id = "hud_stamina_bar_fill";
        staminaFill.textureStem = hudBarSpriteStem(
            splitU > 0.0f ? HudBarState::Full : HudBarState::Empty, snapshot.weapon.chargeMode);
        staminaFill.rect = {clampToFloat(rightBarX + barW * static_cast<double>(1.0f - splitU)),
                            clampToFloat(barTop),
                            clampToFloat(barW * static_cast<double>(splitU)),
                            clampToFloat(barH)};
        staminaFill.uvOffsetU = 0.0f;
        staminaFill.uvWidth = splitU;
        staminaFill.flipX = true;
        staminaFill.fillFraction = reportedFrac;
        staminaFill.tint = {255, 255, 255, 255};
        staminaFill.layer = 3;
        layout.sprites.push_back(std::move(staminaFill));
    }

    // Cover scent indicator if active.
    if (snapshot.vitals.coverScentActive) {
        HudSpriteCommand scent;
        scent.id = "hud_cover_scent";
        scent.textureStem = "cover_scent";
        const float scentSize = clampToFloat(20.0 * uiScale);
        scent.rect = {clampToFloat(healthIconX - scentSize - 6.0 * uiScale),
                      clampToFloat(stripY + (stripH - static_cast<double>(scentSize)) * 0.5),
                      scentSize, scentSize};
        scent.fillFraction = clampf(snapshot.vitals.coverScentRemaining, 0.0f, 1.0f);
        scent.layer = 4;
        layout.sprites.push_back(std::move(scent));
    }

    // Wind indicator (cl_showwind). Place beneath the TSU radar disc when shown.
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

    // Right strip: yellow bullet icon + yellow numeric ammo count on the far
    // right, gated by SDECrosshair::vtable[2] (0x00441116) "showweapon" rule.
    const bool showWeapon = crosshairShowsWeapon(
        snapshot.reticleMode == ReticleMode::Binoculars,
        snapshot.reticleMode == ReticleMode::Scope);
    const float ammoIconY = clampToFloat(stripY + (stripH - ammoIconSize) * 0.5);
    const float ammoIconX = clampToFloat(rightBarRight + ammoGap);
    // Original Primal Prey shows spare magazines/clips beside the dart/bullet/shell icon
    // (e.g. Tranq Pistol starts at 5 spare clips and decrements on reload, not per shot)
    // and spare batteries beside the battery icon for charge weapons.
    int displayedReserveCount = 0;
    if (snapshot.weapon.chargeMode) {
        displayedReserveCount = std::max(0, snapshot.weapon.ammoReserve);
    } else if (snapshot.weapon.maxMag > 0 && snapshot.weapon.ammoReserve > 0) {
        displayedReserveCount =
            (snapshot.weapon.ammoReserve + snapshot.weapon.maxMag - 1) / snapshot.weapon.maxMag;
    } else if (snapshot.weapon.maxMag > 0) {
        displayedReserveCount = 0;
    } else {
        displayedReserveCount = std::max(0, snapshot.weapon.ammoInMag);
    }
    const int clampedAmmo = std::max(0, displayedReserveCount);
    const std::size_t digitCount = std::to_string(clampedAmmo).size();
    const double digitsTotalW =
        static_cast<double>(digitCount) * digitW +
        static_cast<double>(digitCount > 0u ? digitCount - 1u : 0u) * digitSpacing;
    const float digitsStartX = clampToFloat(rightBarRight + ammoGap + ammoIconW + ammoGap);
    const float ammoRight = clampToFloat(static_cast<double>(digitsStartX) + digitsTotalW);
    double eqY = stripY - static_cast<double>(safeLineSpacing) - 20.0;
    if (showWeapon) {
        // Right strip: dark green translucent backing behind the bullet icon
        // and numeric ammo digits, meeting the segmented bar flush so the
        // right HUD is one continuous strip.
        HudSpriteCommand ammoStripBg;
        ammoStripBg.id = "hud_ammo_strip_bg";
        ammoStripBg.textureStem = "hud_icon_back";
        ammoStripBg.rect = {clampToFloat(rightBarRight),
                            clampToFloat(iconStripBgY),
                            clampToFloat((static_cast<double>(ammoRight) + iconStripPadX) - rightBarRight),
                            clampToFloat(iconStripBgH)};
        ammoStripBg.tint = {255, 255, 255, 190};
        ammoStripBg.layer = 2;
        layout.sprites.push_back(std::move(ammoStripBg));

        // cl_lgunimage (VA 0x005EEE24) toggles the HUD weapon/ammo image.
        if (config.clLgunImage) {
            HudSpriteCommand ammoIcon;
            ammoIcon.id = "hud_ammo_icon";
            ammoIcon.textureStem = ammoIconSpriteStem(snapshot.weapon.ammoIcon);
            ammoIcon.rect = {ammoIconX, ammoIconY,
                             clampToFloat(ammoIconW), clampToFloat(ammoIconSize)};
            ammoIcon.uvOffsetU = kAmmoIconUvOffsetU;
            ammoIcon.uvWidth = kAmmoIconUvWidth;
            ammoIcon.tint = {255, 224, 64, 255};
            ammoIcon.layer = 3;
            layout.sprites.push_back(std::move(ammoIcon));
        }

        auto digits = layoutNumericDigits(
            clampedAmmo,
            digitsStartX,
            clampToFloat(stripY + (stripH - digitH) * 0.5),
            clampToFloat(digitW),
            clampToFloat(digitH),
            clampToFloat(digitSpacing),
            "hud_ammo_digit");
        for (auto& d : digits) {
            d.uvOffsetU = kAmmoDigitUvOffsetU;
            d.uvWidth = kAmmoDigitUvWidth;
            d.tint = {255, 224, 64, 255};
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
            ammoText.x = clampToFloat(std::max(0.0, static_cast<double>(ammoRight) - static_cast<double>(textW)));
            double ammoTextY = stripY - static_cast<double>(safeLineSpacing) - 4.0;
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

    // Only show mission outcome banners (HUNT COMPLETE / MISSION FAILED); omit synthetic
    // bottom-left dark callbox/Normal_dinosaurs box per Clint playtest report_20261231_163521.
    // v1.0.18: Hide live "[CALL]" / "Normal_dinosaurs" callbox clutter while keeping explicit banners.
    const bool isClutterCallText =
        (snapshot.callboxText.find("[CALL]") != std::string::npos) ||
        (snapshot.callboxText.find("Normal_dinosaurs") != std::string::npos);
    if (snapshot.callboxActive && !isClutterCallText) {
        HudSpriteCommand cbBg;
        cbBg.id = "hud_callbox_bg";
        cbBg.textureStem = "hud_icon_back";
        cbBg.rect = callboxBgRect;
        const float cbBgY = cbBg.rect.y;
        const float cbBgCenterY = cbBg.rect.centerY();
        cbBg.tint = {14, 24, 18, 225};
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

    // Binoculars target telemetry: original shows top-left green text lines
    // Species / Weight (lbs) / Gender / Distance (m) while a dinosaur is viewed.
    if (snapshot.binocTarget.active && snapshot.reticleMode == ReticleMode::Binoculars &&
        !snapshot.binocTarget.targetName.empty()) {
        const double tx = 18.0 * uiScale;
        // Start below the two-line WIND readout that sits in the same top-left corner.
        double ty = 16.0 * uiScale;
        if (config.clShowWind) {
            ty += 2.0 * (static_cast<double>(safeLineSpacing) + 4.0 * uiScale) + 6.0 * uiScale;
        }
        const double step = static_cast<double>(safeLineSpacing) + 4.0 * uiScale;
        auto pushLine = [&](const std::string& id, const std::string& text) {
            HudTextCommand t;
            t.id = id;
            t.text = text;
            t.x = clampToFloat(tx);
            t.y = clampToFloat(ty);
            t.color = {90, 255, 90, 255};
            t.layer = 11;
            layout.texts.push_back(std::move(t));
            ty += step;
        };
        constexpr float kBinocMaxDetectionRangeMeters = 200.0f;
        if (snapshot.binocTarget.distanceMeters > kBinocMaxDetectionRangeMeters) {
            pushLine("hud_binoc_out_of_range", "Out of Range");
        } else {
            char nbuf[64];
            pushLine("hud_binoc_species", "Species: " + snapshot.binocTarget.targetName);
            std::snprintf(nbuf, sizeof(nbuf), "Weight: %.0f lbs",
                          static_cast<double>(std::max(0.0f, snapshot.binocTarget.weightLbs)));
            pushLine("hud_binoc_weight", nbuf);
            pushLine("hud_binoc_gender", "Gender: " + (snapshot.binocTarget.gender.empty()
                                                          ? std::string("Unknown")
                                                          : snapshot.binocTarget.gender));
            std::snprintf(nbuf, sizeof(nbuf), "Distance: %.0f m",
                          static_cast<double>(std::max(0.0f, snapshot.binocTarget.distanceMeters)));
            pushLine("hud_binoc_distance", nbuf);
        }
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
        // Keep area limits clear of the bottom-center HUD strip, compass dial,
        // hudcallbox (0..200, yb-80..yb-60), and hudtime (0..200, yb-50..yb-25).
        const double clearTopY = std::min({
            static_cast<double>(compassY),
            stripY,
            static_cast<double>(layout.anchors.hudCallbox.y),
            static_cast<double>(layout.anchors.hudTime.y),
        }) - static_cast<double>(safeLineSpacing) - 4.0;
        const double maxVisibleY = std::max(
            0.0,
            static_cast<double>(h) - static_cast<double>(safeGlyphHeight) - 2.0);
        areaText.y = clampToFloat(std::clamp(clearTopY, 0.0, maxVisibleY));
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
