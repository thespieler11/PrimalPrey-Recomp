#include "hud/hud_layout.hpp"

#include "core/sound_refs.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace pp::hud {

namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kDegToRad = kPi / 180.0f;
constexpr float kRadToDeg = 180.0f / kPi;

float clampf(float v, float lo, float hi) noexcept {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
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
        return "crosshair_indicator";
    case ReticleMode::Scope:
        return "crosshair_reticle_cross";
    case ReticleMode::Binoculars:
        return "binoculars";
    case ReticleMode::Default:
    default:
        break;
    }
    switch (color) {
    case ReticleColor::Green: return "crosshair_reticle_green";
    case ReticleColor::Red:   return "crosshair_reticle_red";
    case ReticleColor::Neutral:
    default:                  return "crosshair_reticle_cross";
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

    const float cx = viewportW * 0.5f;
    const float cy = viewportH * 0.5f;
    const float spread = std::max(0.0f, spreadPixels);

    HudColorRgba tint{255, 255, 255, 255};
    if (color == ReticleColor::Green) tint = {96, 255, 96, 255};
    if (color == ReticleColor::Red)   tint = {255, 72, 72, 255};

    // Base reticle dimensions are provisional pending SDECrosshair draw parity.
    float size = 32.0f + spread * 2.0f; // PLACEHOLDER: pending PrimalPrey.exe parity
    if (mode == ReticleMode::Scope) {
        size = std::min(viewportW, viewportH) * 0.72f;
    } else if (mode == ReticleMode::Binoculars) {
        size = std::min(viewportW, viewportH) * 0.85f;
    } else if (mode == ReticleMode::Indicator) {
        size = 48.0f + spread * 2.0f;
    }

    HudSpriteCommand primary;
    primary.id = "reticle_primary";
    primary.textureStem = reticleSpriteStem(mode, color);
    primary.rect = {cx - size * 0.5f, cy - size * 0.5f, size, size};
    primary.tint = tint;
    primary.blend = (mode == ReticleMode::Default && color == ReticleColor::Green)
                        ? CrosshairBlendMode::Additive
                        : CrosshairBlendMode::Modulate2X;
    primary.layer = 5;
    layout.sprites.push_back(std::move(primary));

    if (mode == ReticleMode::Indicator) {
        const float ringSize = size + 16.0f;
        HudSpriteCommand ring;
        ring.id = "reticle_indicator_ring";
        ring.textureStem = "crosshair_indicator_ring";
        ring.rect = {cx - ringSize * 0.5f, cy - ringSize * 0.5f, ringSize, ringSize};
        ring.tint = tint;
        ring.blend = CrosshairBlendMode::Additive;
        ring.layer = 4;
        layout.sprites.push_back(std::move(ring));
    }

    // Center dot for aiming precision.
    const float dotSize = 4.0f;
    HudSpriteCommand dot;
    dot.id = "reticle_dot";
    dot.textureStem = (color == ReticleColor::Red)
                          ? "crosshair_reticle_red"
                          : "crosshair_reticle_green";
    dot.rect = {cx - dotSize * 0.5f, cy - dotSize * 0.5f, dotSize, dotSize};
    dot.tint = tint;
    dot.blend = CrosshairBlendMode::AlphaBlend;
    dot.layer = 6;
    layout.sprites.push_back(std::move(dot));

    return layout;
}

float normalizeAngleDeg(float deg) noexcept {
    float a = std::fmod(deg, 360.0f);
    if (a < 0.0f) a += 360.0f;
    return a;
}

float computeBearingDegrees(float dx, float dz) noexcept {
    if (std::fabs(dx) < 1e-6f && std::fabs(dz) < 1e-6f) return 0.0f;
    // +Z is North (0 deg), +X is East (90 deg), clockwise.
    return normalizeAngleDeg(std::atan2(dx, dz) * kRadToDeg);
}

float computeRelativeBearingDegrees(float targetBearingDeg,
                                    float viewerYawDeg) noexcept {
    float rel = normalizeAngleDeg(targetBearingDeg - viewerYawDeg);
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

    const float dx = input.worldX - viewerX;
    const float dz = input.worldZ - viewerZ;
    const float dist = std::sqrt(dx * dx + dz * dz);
    out.distance = dist;
    out.worldBearingDeg = computeBearingDegrees(dx, dz);
    out.relativeBearingDeg = computeRelativeBearingDegrees(out.worldBearingDeg, viewerYawDeg);

    const float safeRange = (radarRange > 0.001f) ? radarRange : 1.0f;
    float normDist = dist / safeRange;
    if (normDist > 1.0f) {
        normDist = 1.0f;
        out.clampedToEdge = true;
    }

    const float relRad = out.relativeBearingDeg * kDegToRad;
    out.radarX = std::sin(relRad) * normDist;
    out.radarY = -std::cos(relRad) * normDist;

    const float halfFov = (compassFovDeg > 1.0f ? compassFovDeg : 120.0f) * 0.5f;
    out.visibleOnCompassStrip = std::fabs(out.relativeBearingDeg) <= halfFov;
    out.compassStripU = clampf(0.5f + out.relativeBearingDeg / (2.0f * halfFov), 0.0f, 1.0f);
    return out;
}

float BitmapFontMetrics::measureTextWidth(std::string_view text,
                                          float scale) const noexcept {
    if (text.empty()) return 0.0f;
    const float s = (scale > 0.0f) ? scale : 1.0f;
    if (text.size() == 1) return glyphWidth * s;
    return (static_cast<float>(text.size() - 1) * advanceX + glyphWidth) * s;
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

    float curX = x;
    for (std::size_t i = 0; i < s.size(); ++i) {
        const int d = s[i] - '0';
        HudSpriteCommand cmd;
        cmd.id = std::string(idPrefix) + "_" + std::to_string(i);
        cmd.textureStem = hudDigitSpriteStem(d);
        cmd.rect = {curX, y, digitW, digitH};
        cmd.layer = 8;
        out.push_back(std::move(cmd));
        curX += digitW + spacing;
    }
    return out;
}

HudLayout computeHudLayout(const HudConfig& config, const HudSnapshot& snapshot) {
    HudLayout layout;
    layout.reticle = computeReticleLayout(
        config.viewportWidth,
        config.viewportHeight,
        snapshot.reticleMode,
        snapshot.reticleColor,
        snapshot.reticleSpreadPixels);

    for (const auto& sprite : layout.reticle.sprites) {
        layout.sprites.push_back(sprite);
    }

    if (!config.clHud) {
        return layout;
    }

    const float w = config.viewportWidth;
    const float h = config.viewportHeight;
    const float margin = 16.0f; // PLACEHOLDER: pending PrimalPrey.exe parity

    // Top-center compass strip (hud_compass.stx).
    const float compassW = std::min(320.0f, w * 0.4f);
    const float compassH = 28.0f;
    const float compassX = (w - compassW) * 0.5f;
    const float compassY = margin;
    {
        HudSpriteCommand compass;
        compass.id = "hud_compass_strip";
        compass.textureStem = "hud_compass";
        compass.rect = {compassX, compassY, compassW, compassH};
        compass.uvOffsetU = normalizeAngleDeg(snapshot.viewerYawDeg) / 360.0f;
        compass.uvWidth = clampf(config.compassFovDeg / 360.0f, 0.05f, 1.0f);
        compass.layer = 2;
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
            const float blipSize = 10.0f;
            HudSpriteCommand b;
            b.id = "compass_blip_" + p.id;
            b.textureStem = blipSpriteStem(p.kind);
            b.rect = {compassX + p.compassStripU * compassW - blipSize * 0.5f,
                      compassY + compassH * 0.5f - blipSize * 0.5f,
                      blipSize, blipSize};
            b.layer = 3;
            layout.sprites.push_back(std::move(b));
        }
        layout.projectedBlips.push_back(std::move(p));
    }

    // Bottom-left vitals: health & stamina bars.
    const float barW = 140.0f;
    const float barH = 14.0f;
    const float healthFrac = (snapshot.vitals.maxHealth > 0.0f)
                                 ? clampf(snapshot.vitals.health / snapshot.vitals.maxHealth, 0.0f, 1.0f)
                                 : 0.0f;
    const float staminaFrac = (snapshot.vitals.maxStamina > 0.0f)
                                  ? clampf(snapshot.vitals.stamina / snapshot.vitals.maxStamina, 0.0f, 1.0f)
                                  : 0.0f;

    HudSpriteCommand healthIcon;
    healthIcon.id = "hud_health_icon";
    healthIcon.textureStem = "hud_icon_health";
    healthIcon.rect = {margin, h - margin - barH * 2.0f - 8.0f, barH, barH};
    healthIcon.layer = 3;
    layout.sprites.push_back(std::move(healthIcon));

    HudSpriteCommand healthBg;
    healthBg.id = "hud_health_bar_bg";
    healthBg.textureStem = hudBarSpriteStem(HudBarState::Empty, true);
    healthBg.rect = {margin + barH + 6.0f, h - margin - barH * 2.0f - 8.0f, barW, barH};
    healthBg.layer = 2;
    layout.sprites.push_back(std::move(healthBg));

    HudSpriteCommand healthFill;
    healthFill.id = "hud_health_bar_fill";
    healthFill.textureStem = hudBarSpriteStem(HudBarState::Full, true);
    healthFill.rect = {margin + barH + 6.0f, h - margin - barH * 2.0f - 8.0f,
                       barW * healthFrac, barH};
    healthFill.fillFraction = healthFrac;
    healthFill.tint = {220, 64, 64, 255};
    healthFill.layer = 3;
    layout.sprites.push_back(std::move(healthFill));

    HudSpriteCommand staminaBg;
    staminaBg.id = "hud_stamina_bar_bg";
    staminaBg.textureStem = hudBarSpriteStem(HudBarState::Empty, false);
    staminaBg.rect = {margin + barH + 6.0f, h - margin - barH, barW, barH};
    staminaBg.layer = 2;
    layout.sprites.push_back(std::move(staminaBg));

    HudSpriteCommand staminaFill;
    staminaFill.id = "hud_stamina_bar_fill";
    staminaFill.textureStem = hudBarSpriteStem(
        snapshot.vitals.coverScentActive ? HudBarState::Full : HudBarState::Unavailable, false);
    staminaFill.rect = {margin + barH + 6.0f, h - margin - barH, barW * staminaFrac, barH};
    staminaFill.fillFraction = staminaFrac;
    staminaFill.tint = {96, 200, 255, 255};
    staminaFill.layer = 3;
    layout.sprites.push_back(std::move(staminaFill));

    // Cover scent indicator if active.
    if (snapshot.vitals.coverScentActive) {
        HudSpriteCommand scent;
        scent.id = "hud_cover_scent";
        scent.textureStem = "cover_scent";
        scent.rect = {margin, h - margin - barH * 3.0f - 20.0f, 24.0f, 24.0f};
        scent.fillFraction = clampf(snapshot.vitals.coverScentRemaining, 0.0f, 1.0f);
        scent.layer = 3;
        layout.sprites.push_back(std::move(scent));
    }

    // Wind indicator (cl_showwind).
    if (config.clShowWind) {
        char buf[64];
        std::snprintf(buf, sizeof(buf), "WIND %.0f DEG %.1f MPH (%.1f MPS)",
                      static_cast<double>(normalizeAngleDeg(snapshot.vitals.windDirDeg)),
                      static_cast<double>(mpsToMph(snapshot.vitals.windSpeedMps)),
                      static_cast<double>(snapshot.vitals.windSpeedMps));
        HudTextCommand windText;
        windText.id = "hud_wind";
        windText.text = buf;
        windText.x = margin;
        windText.y = margin;
        layout.texts.push_back(std::move(windText));
    }

    // Bottom-right weapon & ammo indicator.
    const float ammoIconSize = 24.0f;
    const float ammoRight = w - margin;
    const float ammoY = h - margin - ammoIconSize;
    HudSpriteCommand ammoIcon;
    ammoIcon.id = "hud_ammo_icon";
    ammoIcon.textureStem = ammoIconSpriteStem(snapshot.weapon.ammoIcon);
    ammoIcon.rect = {ammoRight - ammoIconSize, ammoY, ammoIconSize, ammoIconSize};
    ammoIcon.layer = 3;
    layout.sprites.push_back(std::move(ammoIcon));

    auto digits = layoutNumericDigits(
        snapshot.weapon.ammoInMag,
        ammoRight - ammoIconSize - 40.0f,
        ammoY + 2.0f,
        14.0f,
        20.0f,
        1.0f,
        "hud_ammo_digit");
    for (auto& d : digits) {
        layout.sprites.push_back(std::move(d));
    }

    if (config.clAmmoString) {
        char buf[96];
        if (snapshot.weapon.reloading) {
            std::snprintf(buf, sizeof(buf), "%s RELOAD %d%%",
                          snapshot.weapon.name.c_str(),
                          static_cast<int>(clampf(snapshot.weapon.reloadProgress, 0.0f, 1.0f) * 100.0f));
        } else {
            std::snprintf(buf, sizeof(buf), "%s %d/%d",
                          snapshot.weapon.name.c_str(),
                          snapshot.weapon.ammoInMag,
                          snapshot.weapon.ammoReserve);
        }
        HudTextCommand ammoText;
        ammoText.id = "hud_ammo_text";
        ammoText.text = buf;
        const float textW = config.font.measureTextWidth(ammoText.text);
        ammoText.x = ammoRight - textW;
        ammoText.y = ammoY - config.font.lineSpacing - 4.0f;
        layout.texts.push_back(std::move(ammoText));
    }

    // Equipment slot badges stacked above bottom-right corner.
    float eqY = ammoY - config.font.lineSpacing - 28.0f;
    for (const auto& eq : snapshot.equipment) {
        if (!eq.equipped) continue;
        HudTextCommand eqText;
        eqText.id = "hud_equip_" + std::to_string(eq.slotIndex);
        eqText.text = eq.active ? ("[" + eq.name + "]") : eq.name;
        const float tw = config.font.measureTextWidth(eqText.text);
        eqText.x = ammoRight - tw;
        eqText.y = eqY;
        eqText.color = eq.active ? HudColorRgba{120, 255, 120, 255}
                                 : HudColorRgba{220, 220, 220, 255};
        layout.texts.push_back(std::move(eqText));
        eqY -= config.font.lineSpacing;
    }

    return layout;
}

} // namespace pp::hud
