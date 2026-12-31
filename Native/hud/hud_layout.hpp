#pragma once

#include "core/sss.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <limits>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace pp::hud {

// Blend modes grounded in corpus crosshair*.sss Object Tags:
// - crosshair.sss:          RSSrcBlend="DstColor", RSDstBlend="SrcColor" (Modulate2X)
// - crosshair_add.sss:      RSSrcBlend="One",      RSDstBlend="One"      (Additive)
// - crosshair_multiply.sss: RSSrcBlend="Zero",     RSDstBlend="SrcColor" (Multiply)
enum class CrosshairBlendMode {
    Unknown = 0,
    Modulate2X,
    Additive,
    Multiply,
    AlphaBlend,
};

const char* crosshairBlendModeName(CrosshairBlendMode mode) noexcept;
CrosshairBlendMode parseCrosshairBlendMode(const pp::sss::Document& doc);

// Reticle modes matching PrimalPrey.exe strings:
//   crosshair (VA 0x005F043C), crosshair_indicator (VA 0x005F1B2C),
//   crosshair_scope (VA 0x005F1B74), crosshair_binoculars (VA 0x005F1BA4).
enum class ReticleMode {
    Default = 0,
    Indicator,
    Scope,
    Binoculars,
};

// Reticle colors matching reticle_dot (0x005F1D68), reticle_red (0x005F1D74),
// reticle_green (0x005F1D80) and crosshair_reticle_*.stx assets.
enum class ReticleColor {
    Neutral = 0,
    Green,
    Red,
};

enum class CompassBlipKind {
    Player = 0,
    Dino,
    Goal,
    Item,
};

enum class HudAmmoIcon {
    Bullet = 0,
    Shell,
    Tranq,
    Battery,
};

enum class HudBarState {
    Full = 0,
    Empty,
    Unavailable,
};

// Authentic STX asset stem lookup helpers (names verified against verify-1215/stx).
const char* reticleSpriteStem(ReticleMode mode, ReticleColor color) noexcept;
const char* blipSpriteStem(CompassBlipKind kind) noexcept;
const char* ammoIconSpriteStem(HudAmmoIcon icon) noexcept;
const char* hudBarSpriteStem(HudBarState state, bool solid) noexcept;
const char* hudDigitSpriteStem(int digit) noexcept; // 0..9 -> "hud_icon_0".."hud_icon_9"

struct HudRect {
    float x = 0.0f;
    float y = 0.0f;
    float w = 0.0f;
    float h = 0.0f;

    float centerX() const noexcept { return clampToFloat(static_cast<double>(x) + static_cast<double>(w) * 0.5); }
    float centerY() const noexcept { return clampToFloat(static_cast<double>(y) + static_cast<double>(h) * 0.5); }
    float right() const noexcept { return clampToFloat(static_cast<double>(x) + static_cast<double>(w)); }
    float bottom() const noexcept { return clampToFloat(static_cast<double>(y) + static_cast<double>(h)); }

  private:
    static float clampToFloat(double v) noexcept {
        if (!std::isfinite(v)) return 0.0f;
        constexpr double kMaxF = static_cast<double>(std::numeric_limits<float>::max());
        return static_cast<float>(std::clamp(v, -kMaxF, kMaxF));
    }
};

struct HudColorRgba {
    std::uint8_t r = 255;
    std::uint8_t g = 255;
    std::uint8_t b = 255;
    std::uint8_t a = 255;
};

struct HudSpriteCommand {
    std::string id;
    std::string textureStem;
    HudRect rect{};
    HudColorRgba tint{};
    CrosshairBlendMode blend = CrosshairBlendMode::AlphaBlend;
    float uvOffsetU = 0.0f;
    float uvWidth = 1.0f;
    float fillFraction = 1.0f; // [0..1] for bars
    int layer = 0;
    float rotationRad = 0.0f; // Clockwise rotation in radians around quad center (circular radar/beam).
    bool flipX = false;       // Mirror UVs horizontally (e.g. right-side HUD bar curved around compass).
};

struct HudTextCommand {
    std::string id;
    std::string text;
    float x = 0.0f;
    float y = 0.0f;
    float scale = 1.0f;
    HudColorRgba color{};
    int layer = 10;
};

struct ReticleLayout {
    ReticleMode mode = ReticleMode::Default;
    ReticleColor color = ReticleColor::Neutral;
    std::vector<HudSpriteCommand> sprites;
};

// Compute centered reticle sprite layout. Exact pixel sizes are provisional
// pending SDECrosshair (005C1B30) full draw-path disassembly.
ReticleLayout computeReticleLayout(float viewportW,
                                   float viewportH,
                                   ReticleMode mode,
                                   ReticleColor color,
                                   float spreadPixels = 0.0f);

// SDECrosshair::vtable[1] (0x0043FB67) sets model scale 0x41800000 (16.0f) at 0x0043FBF2.
inline constexpr float kSdeCrosshairModelScale = 16.0f;

// SDECrosshair::vtable[2] (0x00441116) command flags:
//   "setscope"     -> [this+0xb0] (0x004412D9)
//   "setbinoc"     -> [this+0xb4] (0x00441245)
//   "setsolidbar"  -> [this+0xb8] (0x0044128F)
//   "setlethal"    -> [this+0xac] (0x00441323)
// "showweapon" returns false when binocular flag (+0xb4) == 1 or scope flag (+0xb0) == 1.
constexpr bool crosshairShowsWeapon(bool binocularActive, bool scopeActive) noexcept {
    return !binocularActive && !scopeActive;
}

// 10-segment bar model matching SDECrosshair::vtable[4] (0x0044010A, vt=0x005C1B30):
//   bar_right_10 (0x005F1BDC), bar_right_20 (0x005F1BEC), ...
//   Right bar ([this+0xa4], int) is set via SDECrosshair::vtable[7] (0x00441880)
//   from activeWeapon->vt[6]() at 0x004B2215 -> 0x004B27E9 (player + 0x220[slot]).
//   All SDW* weapons (SDWFoam, SDWRail, SDWRifle, SDWShrink, SDWStasis, SDWTranq,
//   SDWTranqR) inherit vt[6] = 0x0045F194:
//     if ([this+0x174] == 1) return max(0, [this+0x170]);         // discrete ammo
//     else                   return (int)([this+0x138] * 10.0f);  // 0..10 charge (0x005C0FBC=10.0f)
//   SDW base ctor (0x0045ED43..0x0045ED84) initializes [this+0x138]=1.0f,
//   [this+0x170]=6, [this+0x174]=1. SDWRail canFire (0x0046410B) checks
//   [this+0x138] >= [this+0x12c] when [this+0x174] != 1.
//   Left bar ([this+0xa8], float) is set via SDECrosshair::vtable[9] (0x004418A0)
//   from player->0x451290() ([player+0xdc], health) at 0x004B27F9 -> 0x004B281E.
//   [this+0xbc] is zero-initialized at 0x0043F949 / 0x0044197A and not written elsewhere
//   inside SDECrosshair.
//   thresholds 0.1..0.9 from floats_and_tables.txt VAs:
//   0x005C1710 (0.1), 0x005C10B0 (0.2), 0x005C16F8 (0.3), 0x005C1B88 (0.4),
//   0x005C18F0 (0.5), 0x005C1B80 (0.6), 0x005C1A28 (0.7), 0x005C1B78 (0.8),
//   0x005C1738 (0.9).
inline constexpr std::size_t kCrosshairBarSegmentCount = 10;

// SDECrosshair::vtable[4] (0x0044010A) material/frame indices:
//   default palette ([this+0xb8] != 1): off=0, dim=1, active=2
//   alternate palette ([this+0xb8] == 1): adds stride +3 (off=3, dim=4, active=5)
inline constexpr int kCrosshairBarFrameOff = 0;       // [ebp-0x20] when [this+0xa4] > 0
inline constexpr int kCrosshairBarFrameDim = 1;       // [ebp-0x1c] base/unlit frame
inline constexpr int kCrosshairBarFrameActive = 2;    // [ebp-0x28] when [this+0xbc] <= idx
inline constexpr int kCrosshairBarPaletteStride = 3;  // +3 shift at 0x0044016B..0x0044017D

struct CrosshairBarSegment {
    int percentLabel = 10; // 10, 20, ..., 100
    std::string name;      // e.g. "bar_right_10"
    float threshold = 0.0f;
    bool lit = false;
    bool alternatePalette = false; // +0xb8 == 1 shifts material index by +3
    int frameIndex = kCrosshairBarFrameDim; // 0/1/2 (or 3/4/5 with alternatePalette)
};

std::array<CrosshairBarSegment, kCrosshairBarSegmentCount>
computeCrosshairBarSegments(float normalizedValue,
                            bool alternatePalette = false,
                            bool barHidden = false);

// SDECrosshair::vtable[14] (0x004413AD, vt=0x005C1B30) target raycast constants:
//   0x0044143D: mov dword ptr [eax], 0xbf800000  (-1.0f sentinel when no hit / throttled)
//   0x00441449: add ecx, 0xfa                    (250 ms throttle vs tick [0x70ecc0])
//   0x004414EB: push 0x44800000                  (1024.0f max raycast range)
inline constexpr std::uint32_t kCrosshairTargetRaycastIntervalMs = 250;
inline constexpr float kCrosshairTargetRaycastRange = 1024.0f;
inline constexpr float kCrosshairTargetNoHitDistance = -1.0f;

// Deterministic throttle state matching SDECrosshair::vtable[14] (0x004413AD).
struct CrosshairTargetProbe {
    std::uint32_t lastRaycastTickMs = 0;
    float lastDistance = kCrosshairTargetNoHitDistance;
    bool initialized = false;

    bool shouldRaycast(std::uint32_t nowTickMs) const noexcept;
    float recordResult(std::uint32_t nowTickMs, float rawDistance) noexcept;
    void reset() noexcept;
};

// Compass / radar / tracker bearing & blip projection.
// World convention: +Z = North (0 deg), +X = East (90 deg), clockwise.
float normalizeAngleDeg(float deg) noexcept;
float computeBearingDegrees(float dx, float dz) noexcept;
float computeRelativeBearingDegrees(float targetBearingDeg, float viewerYawDeg) noexcept;

struct RadarBlipInput {
    std::string id;
    CompassBlipKind kind = CompassBlipKind::Dino;
    float worldX = 0.0f;
    float worldZ = 0.0f;
};

struct ProjectedBlip {
    std::string id;
    CompassBlipKind kind = CompassBlipKind::Dino;
    float distance = 0.0f;
    float worldBearingDeg = 0.0f;
    float relativeBearingDeg = 0.0f; // [-180, +180]
    float radarX = 0.0f;             // [-1, +1] normalized inside radar disc
    float radarY = 0.0f;             // [-1, +1], -1 = forward/top
    float compassStripU = 0.5f;      // [0, 1] across visible compass FOV
    bool clampedToEdge = false;
    bool visibleOnCompassStrip = false;
};

ProjectedBlip projectRadarBlip(float viewerX,
                               float viewerZ,
                               float viewerYawDeg,
                               float radarRange,
                               float compassFovDeg,
                               const RadarBlipInput& input) noexcept;

// Radar / Tracker Sensor Unit (TSU) disc layout using authentic STX stems:
// tsu, tsu_map, tsu_compass, tsu_beam, tsu_blip_player, tsu_blip_*.
struct RadarDiscConfig {
    float centerX = 100.0f;
    float centerY = 100.0f;
    float diameter = 148.0f; // PLACEHOLDER: pending PrimalPrey.exe parity
    float blipSize = 10.0f;
    bool showMapLayer = true;
    bool showBeamLayer = true;
    float beamAngleDeg = 0.0f;
};

std::vector<HudSpriteCommand> computeRadarDiscLayout(
    const RadarDiscConfig& disc,
    float viewerYawDeg,
    const std::vector<ProjectedBlip>& projectedBlips);

// Weapon, ammo, and equipment HUD state.
struct HudWeaponState {
    int slotIndex = 0;
    std::string name;
    HudAmmoIcon ammoIcon = HudAmmoIcon::Bullet;
    int ammoInMag = 0;
    int maxMag = 0;
    int ammoReserve = 0;
    bool reloading = false;
    float reloadProgress = 0.0f; // [0..1]
    // Energy/charge mode matching SDW*::vt[6]() (0x0045F194): when chargeMode
    // is true ([this+0x174] != 1), the right-side bar and digit readout track
    // normalized weapon charge [0..1] (display count trunc(charge * 10)).
    bool chargeMode = false;
    float charge = 1.0f; // [0..1]
    bool firing = false;
};

struct HudEquipmentSlot {
    int slotIndex = 0;
    std::string name;
    bool equipped = false;
    bool active = false;
    float charge = 1.0f; // [0..1]
};

// Vitals, cover scent, and wind HUD state (cvars cl_hud, cl_ammostring,
// cl_huddepth, cl_showwind, game_wind_dir, game_wind_mph, game_wind_mps).
struct HudVitalsState {
    float health = 100.0f;
    float maxHealth = 100.0f;
    float stamina = 100.0f;
    float maxStamina = 100.0f;
    bool coverScentActive = false;
    float coverScentRemaining = 0.0f; // [0..1]
    float windDirDeg = 0.0f;          // game_wind_dir
    float windSpeedMps = 0.0f;        // game_wind_mps
};

// Exact wind speed conversion constants cited from PrimalPrey.exe
// (SHA-256 4FE6AEB8...B6278) floats_and_tables.txt:
// - 0x005C4930 (f64 3600.0)   xref 0x004D7DD6 SWeather::vtable[1] (vt=0x005C4910)
// - 0x005C4928 (f64 1609.344) xref 0x004D7DDC SWeather::vtable[1] (vt=0x005C4910)
inline constexpr double kSecondsPerHour = 3600.0;
inline constexpr double kMetersPerMile = 1609.344;

inline float mpsToMph(float mps) noexcept {
    if (!std::isfinite(mps)) return 0.0f;
    const double v = static_cast<double>(mps) * (kSecondsPerHour / kMetersPerMile);
    const double maxF = static_cast<double>(std::numeric_limits<float>::max());
    if (v > maxF) return std::numeric_limits<float>::max();
    if (v < -maxF) return -std::numeric_limits<float>::max();
    return static_cast<float>(v);
}

inline float mphToMps(float mph) noexcept {
    if (!std::isfinite(mph)) return 0.0f;
    const double v = static_cast<double>(mph) * (kMetersPerMile / kSecondsPerHour);
    const double maxF = static_cast<double>(std::numeric_limits<float>::max());
    if (v > maxF) return std::numeric_limits<float>::max();
    if (v < -maxF) return -std::numeric_limits<float>::max();
    return static_cast<float>(v);
}

// 8-point compass cardinal label for a bearing/wind direction in degrees
// (+Z = 0 deg "N", +X = 90 deg "E", clockwise).
const char* windDirectionCardinal(float deg) noexcept;

struct BitmapFontMetrics {
    float glyphWidth = 10.0f;   // PLACEHOLDER: pending PrimalPrey.exe parity
    float glyphHeight = 14.0f;  // PLACEHOLDER: pending PrimalPrey.exe parity
    float advanceX = 9.0f;      // PLACEHOLDER: pending PrimalPrey.exe parity
    float lineSpacing = 16.0f;  // PLACEHOLDER: pending PrimalPrey.exe parity

    float measureTextWidth(std::string_view text, float scale = 1.0f) const noexcept;
};

struct HudConfig {
    float viewportWidth = 1024.0f;
    float viewportHeight = 768.0f;
    bool clHud = true;          // VA 0x005EECFC
    bool clAmmoString = false;  // VA 0x005EED28 (debug cvar; off by default in original)
    bool clShowWind = false;    // VA 0x005EEE04 (debug cvar; off by default in original)
    bool clLgunImage = true;   // VA 0x005EEE24 (cl_lgunimage)
    // Authentic default hunt HUD has NO always-on minimap/radar; the TSU map
    // tool is toggled on explicitly via the M key.
    bool showRadarDisc = false;
    float radarRange = 120.0f; // PLACEHOLDER: pending PrimalPrey.exe parity
    float compassFovDeg = 120.0f;
    BitmapFontMetrics font{};
};

// Screen anchor regions corresponding to screens.scr layouts referenced in
// PrimalPrey.exe strings_gameplay.txt:
// - hudweapon  ("layout h/s hudweapon screens.scr:hudweapon",  0x005F1030, 0x005F10E4)
// - hudcallbox ("layout s/h hudcallbox screens.scr:hudcallbox", 0x005F18E4, 0x005F1A00)
// - hudtime    ("layout h/s hud screens.scr:hudtime",           0x005F5418, 0x005F563C, 0x005F6098)
// - binocinfo  ("layout s binocinfo screens.scr:hiresbinoc",    0x005F16B8)
//              ("layout s binocinfo screens.scr:lowresbinoc",   0x005F16E4)
struct HudScreenAnchors {
    HudRect hudWeapon{};
    HudRect hudCallbox{};
    HudRect hudTime{};
    HudRect binocInfo{};
    bool binocHighRes = false;
};

// Area limitations readout matching PrimalPrey.exe VA 0x005F331C:
// "Area Limitations: Vision:%.0f%% Scent:%.0f%% Sound:%.0f%%"
struct AreaLimitations {
    bool valid = false;
    float visionPct = 100.0f;
    float scentPct = 100.0f;
    float soundPct = 100.0f;
};

// Binoculars/scope target telemetry readout anchored to screens.scr:hiresbinoc / lowresbinoc.
struct BinocTargetReadout {
    bool active = false;
    std::string targetName;
    float distanceMeters = 0.0f;
    float bearingDeg = 0.0f;
    float zoomFactor = 1.0f;
    float weightLbs = 0.0f;
    std::string gender;
};

HudScreenAnchors computeHudScreenAnchors(float viewportW,
                                         float viewportH,
                                         float margin = 16.0f) noexcept;

struct HudSnapshot {
    float viewerX = 0.0f;
    float viewerZ = 0.0f;
    float viewerYawDeg = 0.0f;
    ReticleMode reticleMode = ReticleMode::Default;
    ReticleColor reticleColor = ReticleColor::Neutral;
    float reticleSpreadPixels = 0.0f;
    float crosshairBarValue = -1.0f; // < 0 hides SDECrosshair 10-segment bar
    bool crosshairBarAlternatePalette = false;
    HudWeaponState weapon{};
    std::vector<HudEquipmentSlot> equipment;
    HudVitalsState vitals{};
    std::vector<RadarBlipInput> blips;
    bool callboxActive = false;
    std::string callboxText;
    bool showHudTime = false;
    float missionTimeSeconds = 0.0f;
    AreaLimitations areaLimitations{};
    BinocTargetReadout binocTarget{};
};

struct HudLayout {
    ReticleLayout reticle{};
    HudScreenAnchors anchors{};
    std::vector<CrosshairBarSegment> crosshairBar;
    std::vector<ProjectedBlip> projectedBlips;
    std::vector<HudSpriteCommand> sprites;
    std::vector<HudTextCommand> texts;
};

// Build a deterministic headless HUD layout without any window or GPU context.
HudLayout computeHudLayout(const HudConfig& config, const HudSnapshot& snapshot);

// Lay out an integer as authentic hud_icon_0..hud_icon_9 digit sprites.
std::vector<HudSpriteCommand> layoutNumericDigits(int value,
                                                  float x,
                                                  float y,
                                                  float digitW,
                                                  float digitH,
                                                  float spacing = 1.0f,
                                                  std::string_view idPrefix = "digit");

// Metadata loaded directly from STX textures (pp::StexTexture) for authentic
// HUD sprite sizing and digit/glyph metrics.
struct HudSpriteMeta {
    std::string stem;
    std::string filename;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::size_t regionCount = 0;
    bool hasAlphaMask = false;
};

class HudSpriteCatalog {
public:
    // Strip optional corpus numeric prefix ("0235-hud_icon_0.stx" -> "hud_icon_0").
    static std::string normalizeStxStem(std::string_view filenameOrStem);

    // Scan a flat directory of .stx files and record metadata via pp::StexTexture.
    bool loadDirectory(const std::filesystem::path& stxDir,
                       std::vector<std::string>* errors = nullptr);

    void addEntry(HudSpriteMeta meta);
    const HudSpriteMeta* find(std::string_view stem) const;
    std::size_t size() const noexcept { return byStem_.size(); }
    const std::map<std::string, HudSpriteMeta>& entries() const noexcept { return byStem_; }

    // Derive BitmapFontMetrics from loaded hud_icon_0..hud_icon_9 textures.
    // Returns false and leaves `out` unchanged if none of the digit textures exist.
    bool deriveDigitFontMetrics(BitmapFontMetrics& out, float displayScale = 1.0f) const noexcept;

private:
    std::map<std::string, HudSpriteMeta> byStem_;
};

} // namespace pp::hud
