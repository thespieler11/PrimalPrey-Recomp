#include "render.hpp"
#include <array>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <limits>
#include <string>
#include <vector>

namespace {
namespace fs = std::filesystem;
using pp::Reader;
using pp::require;

template <class Action>
void expectInvalid(Action action) {
    try {
        action();
    } catch (const std::runtime_error&) {
        return;
    }
    throw std::runtime_error("malformed input accepted");
}

struct Bytes {
    std::vector<char> bytes;
    void u8(unsigned v) { bytes.push_back(static_cast<char>(v & 0xFFu)); }
    void u16(unsigned v) { u8(v); u8(v >> 8); }
    void u32(std::uint32_t v) { u16(v); u16(v >> 16); }
    void real(float v) { std::uint32_t bits = 0; std::memcpy(&bits, &v, sizeof bits); u32(bits); }
    void zero(std::size_t n) { bytes.insert(bytes.end(), n, 0); }
    void raw(const std::string& s) { bytes.insert(bytes.end(), s.begin(), s.end()); }
    void str(const std::string& s) { u16(static_cast<unsigned>(s.size())); raw(s); }
};

void testSynthetic() {
    Bytes b;
    b.raw("SSMO");
    b.u32(1);
    // 3 vertices, 2 triangles, 1 material, 3 frames, 2 clips, 3 groups, 0 model tags.
    for (unsigned n : {3u, 2u, 1u, 3u, 2u, 3u, 0u}) b.u16(n);
    for (unsigned g : {0u, 2u}) {
        b.u16(0); b.u16(1); b.u16(2); b.zero(26); b.u16(g); b.zero(2);
    }
    b.zero(4); b.str("file;tex.stx");

    const std::array<std::array<std::uint32_t, 2>, 3> fPrefix{{
        {0x01020304u, 0x89ABCDEFu}, {0u, 0xFFFFFFFFu}, {0x11223344u, 0x55667788u}
    }};
    const std::array<std::string, 3> fNames{"f_zero", "", "f_two"};
    const std::array<std::vector<std::uint8_t>, 3> fBytes{{
        {0x00u, 0x01u, 0x80u}, {0xFFu, 0x00u, 0x7Fu}, {0x02u, 0xFEu, 0x01u}
    }};
    for (std::size_t i = 0; i < 3; ++i) {
        b.u32(fPrefix[i][0]); b.u32(fPrefix[i][1]); b.str(fNames[i]);
        for (std::uint8_t v : fBytes[i]) b.u8(v);
        const float z = static_cast<float>(i);
        for (float v : {0.f, 0.f, z, 1.f, 0.f, z, 0.f, 1.f, z}) b.real(v);
    }

    const std::array<std::array<std::uint32_t, 2>, 2> cPrefix{{
        {0x10203040u, 0x90A0B0C0u}, {0xDEAD0001u, 0u}
    }};
    const std::array<std::string, 2> cNames{"clip_a", "clip_b"};
    const std::array<std::vector<unsigned>, 2> cKeys{{{0u, 2u, 1u}, {2u}}};
    const std::array<std::vector<float>, 2> cDur{{{0.5f, 0.0f, 1.25f}, {-0.25f}}};
    const std::size_t clipCountPos = b.bytes.size() + 8;
    for (std::size_t i = 0; i < 2; ++i) {
        b.u32(cPrefix[i][0]); b.u32(cPrefix[i][1]);
        b.u16(static_cast<unsigned>(cKeys[i].size()));
        b.str(cNames[i]);
        for (unsigned k : cKeys[i]) b.u16(k);
        for (float d : cDur[i]) b.real(d);
    }

    const std::array<std::uint32_t, 3> gFlags0{0x00000008u, 0x000000B2u, 0x80000402u};
    const std::array<std::uint32_t, 3> gFlags1{0x00000000u, 0x12345678u, 0xFEDCBA98u};
    const std::vector<std::string> gNames{"grp_0", "", "grp_2"};
    for (std::size_t i = 0; i < 3; ++i) {
        b.u32(gFlags0[i]); b.u32(gFlags1[i]); b.str(gNames[i]);
        if (i == 0) { b.u16(1); b.u16(0); b.str("skin0"); } else { b.u16(0); }
        if (i == 2) { b.u16(1); b.u8(0); b.str("k"); b.str("v"); } else { b.u16(0); }
    }

    Reader good(b.bytes);
    const pp::Model m(good);
    require(m.frames.size() == 3 && m.frameInfo.size() == 3, "frame count");
    require(m.groupskins.size() == 3 && m.groupNames == gNames, "group names");
    require(m.groupFlags0 == std::vector<std::uint32_t>(gFlags0.begin(), gFlags0.end()), "group flags0");
    require(m.groupFlags1 == std::vector<std::uint32_t>(gFlags1.begin(), gFlags1.end()), "group flags1");
    require(m.clips.size() == 2, "clip count");
    for (std::size_t i = 0; i < 3; ++i) {
        require(m.frameInfo[i].prefix == fPrefix[i], "frame prefix");
        require(m.frameInfo[i].name == fNames[i], "frame name");
        require(m.frameInfo[i].groupBytes == fBytes[i], "frame groupBytes");
    }
    for (std::size_t i = 0; i < 2; ++i) {
        require(m.clips[i].prefix == cPrefix[i] && m.clips[i].name == cNames[i], "clip metadata");
        require(m.clips[i].keys == cKeys[i] && m.clips[i].duration == cDur[i], "clip payload");
    }

    for (std::size_t n = 0; n < b.bytes.size(); ++n) {
        Reader prefix(std::vector<char>(b.bytes.begin(), b.bytes.begin() + static_cast<std::ptrdiff_t>(n)));
        expectInvalid([&] { pp::Model rejected(prefix); });
    }
    for (std::size_t pos : {std::size_t{18}, clipCountPos}) {
        Reader huge(b.bytes);
        huge.bytes.at(pos) = static_cast<char>(0xFF);
        huge.bytes.at(pos + 1) = static_cast<char>(0xFF);
        expectInvalid([&] { pp::Model rejected(huge); });
    }
    Reader extra(b.bytes);
    extra.bytes.push_back(0);
    expectInvalid([&] { pp::Model rejected(extra); });
}

struct SynthTri {
    unsigned i0 = 0u, i1 = 0u, i2 = 0u;
    unsigned group = 0u;
};

struct SynthGroup {
    std::uint32_t flags0 = 0x02u;
    std::uint32_t flags1 = 0u;
    std::string name;
};

struct SynthFrame {
    std::vector<std::uint8_t> groupBytes;
    std::vector<pp::Point> verts;
};

struct SynthClip {
    std::string name;
    std::vector<unsigned> keys;
    std::vector<float> duration;
};

pp::Model buildSyntheticModel(const std::vector<SynthTri>& tris,
                              const std::vector<SynthGroup>& groups,
                              const std::vector<SynthFrame>& frames,
                              const std::vector<SynthClip>& clips = {}) {
    require(!frames.empty() && !frames[0].verts.empty(), "synthetic frames");
    const std::size_t vertCount = frames[0].verts.size();
    Bytes b;
    b.raw("SSMO");
    b.u32(1u);
    b.u16(static_cast<unsigned>(vertCount));
    b.u16(static_cast<unsigned>(tris.size()));
    b.u16(0u); // materials
    b.u16(static_cast<unsigned>(frames.size()));
    b.u16(static_cast<unsigned>(clips.size()));
    b.u16(static_cast<unsigned>(groups.size()));
    b.u16(0u); // model tags
    for (const auto& t : tris) {
        b.u16(t.i0); b.u16(t.i1); b.u16(t.i2);
        b.zero(26);
        b.u16(t.group);
        b.zero(2);
    }
    for (std::size_t f = 0; f < frames.size(); ++f) {
        require(frames[f].verts.size() == vertCount, "synthetic frame vert count");
        require(frames[f].groupBytes.size() == groups.size(), "synthetic frame groupBytes");
        b.u32(0u); b.u32(0u);
        b.str("f" + std::to_string(f));
        for (std::uint8_t gb : frames[f].groupBytes) b.u8(gb);
        for (const pp::Point& p : frames[f].verts) {
            b.real(p.x); b.real(p.y); b.real(p.z);
        }
    }
    for (const auto& c : clips) {
        require(c.keys.size() == c.duration.size(), "synthetic clip alignment");
        b.u32(0u); b.u32(0u);
        b.u16(static_cast<unsigned>(c.keys.size()));
        b.str(c.name);
        for (unsigned k : c.keys) b.u16(k);
        for (float d : c.duration) b.real(d);
    }
    for (const auto& g : groups) {
        b.u32(g.flags0); b.u32(g.flags1);
        b.str(g.name);
        b.u16(0u); // skins
        b.u16(0u); // tags
    }
    Reader r(b.bytes);
    return pp::Model(r);
}

std::size_t countDrawnPixels(const pp::Canvas& canvas) {
    std::size_t count = 0;
    for (float z : canvas.depth) {
        if (z > -1e29f) ++count;
    }
    return count;
}

void testCanvasGroupVisibility() {
    const std::vector<pp::Point> unitSquare{
        {0.f, -1.f, -1.f}, {0.f, 1.f, -1.f}, {0.f, 1.f, 1.f}, {0.f, -1.f, 1.f}
    };
    const std::vector<SynthTri> unitTris{{0u, 1u, 2u, 0u}, {0u, 2u, 3u, 0u}};
    const std::uint8_t kShow = 1u;
    const std::uint8_t kHide = 0u;

    // 1. Standalone flags0=0x08 "Normal" anchor draws 0 pixels even with groupBytes=1.
    const pp::Model anchorOnly = buildSyntheticModel(
        unitTris, {{0x08u, 0u, "Normal"}}, {{{kShow}, unitSquare}});
    pp::Canvas anchorCanvas(128, 128);
    anchorCanvas.draw(anchorOnly, 0u, 0.0, 0.0f);
    require(countDrawnPixels(anchorCanvas) == 0u, "flags0=0x08 anchor must draw 0 pixels");
    require(!pp::Canvas::groupInBounds(anchorOnly, 0u), "flags0=0x08 excluded from framing bounds");
    require(!pp::Canvas::groupVisible(anchorOnly, 0u, 0u), "flags0=0x08 hidden");

    // Non-vacuous visible control: identical geometry with flags0=0x02 draws strongly.
    const pp::Model visibleOnly = buildSyntheticModel(
        unitTris, {{0x02u, 0u, "Body"}}, {{{kShow}, unitSquare}});
    pp::Canvas visibleCanvas(128, 128);
    visibleCanvas.draw(visibleOnly, 0u, 0.0, 0.0f);
    const std::size_t visibleCount = countDrawnPixels(visibleCanvas);
    require(visibleCount > 5000u, "visible control must rasterize");
    require(pp::Canvas::groupInBounds(visibleOnly, 0u), "flags0=0x02 included in framing bounds");
    require(pp::Canvas::groupVisible(visibleOnly, 0u, 0u), "flags0=0x02 visible");

    // 2. Distant "Normal" anchor (flags0=0x08, groupBytes=1) draws 0 pixels and is excluded from framing bounds.
    const std::vector<pp::Point> farAnchorAndBody{
        {0.f, -1.f, -20.f}, {0.f, 1.f, -20.f}, {0.f, 1.f, -18.f}, {0.f, -1.f, -18.f},
        {0.f, -1.f, -1.f},  {0.f, 1.f, -1.f},  {0.f, 1.f, 1.f},   {0.f, -1.f, 1.f}
    };
    const std::vector<SynthTri> twoGroupTris{
        {0u, 1u, 2u, 0u}, {0u, 2u, 3u, 0u},
        {4u, 5u, 6u, 1u}, {4u, 6u, 7u, 1u}
    };
    const pp::Model bodyWithAnchor = buildSyntheticModel(
        twoGroupTris,
        {{0x08u, 0u, "Normal"}, {0x02u, 0u, "Body"}},
        {{{kShow, kShow}, farAnchorAndBody}});
    pp::Canvas bodyWithAnchorCanvas(128, 128);
    bodyWithAnchorCanvas.draw(bodyWithAnchor, 0u, 0.0, 0.0f);
    require(bodyWithAnchorCanvas.depth == visibleCanvas.depth,
            "flags0=0x08 anchor must not draw or perturb framing bounds");
    require(countDrawnPixels(bodyWithAnchorCanvas) == visibleCount, "anchor-excluded pixel count");

    // Non-anchor hidden group (flags0=0x00) is likewise excluded from drawing and framing bounds.
    const pp::Model bodyWithHidden = buildSyntheticModel(
        twoGroupTris,
        {{0x00u, 0u, "Hidden"}, {0x02u, 0u, "Body"}},
        {{{kShow, kShow}, farAnchorAndBody}});
    pp::Canvas bodyWithHiddenCanvas(128, 128);
    bodyWithHiddenCanvas.draw(bodyWithHidden, 0u, 0.0, 0.0f);
    require(bodyWithHiddenCanvas.depth == visibleCanvas.depth,
            "flags0=0x00 hidden group must not draw or perturb framing bounds");

    // Combined 0x02|0x08 edge case: excluded from AABB (0051C134..0051C5D3), visibility follows 0x02 & groupBytes.
    const pp::Model anchorBitPlusVis = buildSyntheticModel(
        unitTris, {{0x0Au, 0u, "AnchorVis"}}, {{{kShow}, unitSquare}, {{kHide}, unitSquare}});
    require(!pp::Canvas::groupInBounds(anchorBitPlusVis, 0u), "0x08 excludes group from bounds");
    require(pp::Canvas::groupVisible(anchorBitPlusVis, 0u, 0u), "0x02 with groupBytes=1 is visible");
    require(!pp::Canvas::groupVisible(anchorBitPlusVis, 1u, 0u), "0x02 with groupBytes=0 is hidden");

    // 3. Active-frame groupBytes[g] == 0 hides that group while keeping framing stable across clip frames.
    const std::vector<pp::Point> twoSquares{
        {0.f, -2.f, -1.f}, {0.f, 0.f, -1.f}, {0.f, 0.f, 1.f}, {0.f, -2.f, 1.f},
        {0.f,  1.f, -1.f}, {0.f, 3.f, -1.f}, {0.f, 3.f, 1.f}, {0.f,  1.f, 1.f}
    };
    const pp::Model perFrameVis = buildSyntheticModel(
        twoGroupTris,
        {{0x02u, 0u, "Body"}, {0x02u, 0u, "Addon"}},
        {{{kShow, kShow}, twoSquares}, {{kShow, kHide}, twoSquares}},
        {{"toggle", {0u, 1u}, {1.0f, 1.0f}}});
    pp::Canvas frame0Canvas(128, 128);
    pp::Canvas frame1Canvas(128, 128);
    frame0Canvas.draw(perFrameVis, 0u, 0.0, 0.0f);
    frame1Canvas.draw(perFrameVis, 0u, 1.2, 0.0f);
    const std::size_t frame0Count = countDrawnPixels(frame0Canvas);
    const std::size_t frame1Count = countDrawnPixels(frame1Canvas);
    require(frame1Count > 1000u && frame0Count > frame1Count + 1000u,
            "frameInfo[a].groupBytes==0 must hide group on active frame");
    for (std::size_t i = 0; i < frame1Canvas.depth.size(); ++i) {
        if (frame1Canvas.depth[i] > -1e29f) {
            require(frame1Canvas.depth[i] == frame0Canvas.depth[i] &&
                        frame1Canvas.pixels[i] == frame0Canvas.pixels[i],
                    "visible group framing must stay identical across per-frame groupBytes toggle");
        }
    }
}

bool nearFloat(float a, float b, float eps = 1e-5f) {
    return std::isfinite(a) && std::isfinite(b) && std::abs(a - b) <= eps;
}

bool nearDouble(double a, double b, double eps = 1e-9) {
    return std::isfinite(a) && std::isfinite(b) && std::abs(a - b) <= eps;
}

void testClipPlaybackSynthetic() {
    auto shiftedSquare = [](float yOffset, float zOffset) {
        return std::vector<pp::Point>{
            {0.f, -1.f + yOffset, -1.f + zOffset},
            {0.f,  1.f + yOffset, -1.f + zOffset},
            {0.f,  1.f + yOffset,  1.f + zOffset},
            {0.f, -1.f + yOffset,  1.f + zOffset},
        };
    };
    const std::vector<SynthTri> unitTris{{0u, 1u, 2u, 0u}, {0u, 2u, 3u, 0u}};
    const std::uint8_t kShow = 1u;
    const std::uint8_t kHide = 0u;

    // 4-frame synthetic model with clips exercising exact timing, sub-ms durations, wrap, clamp,
    // non-zero start keys, zero/negative durations, single-key clips, and empty clips.
    const pp::Model m = buildSyntheticModel(
        unitTris,
        {{0x02u, 0u, "Body"}},
        {
            {{kShow}, shiftedSquare(-2.0f, 0.0f)}, // frame 0
            {{kShow}, shiftedSquare( 2.0f, 0.0f)}, // frame 1
            {{kShow}, shiftedSquare( 0.0f, -1.5f)}, // frame 2
            {{kShow}, shiftedSquare( 0.0f,  1.5f)}, // frame 3
        },
        {
            {"subms_nonzero", {2u, 3u, 1u}, {0.25f, 0.0005f, 0.5f}},   // clip 0: total = 0.7505
            {"third_fp",      {2u, 3u, 1u}, {0.1f, 0.1f, 0.1f}},       // clip 1: FP boundary test
            {"unit_cycle",    {2u, 3u, 1u}, {0.25f, 0.25f, 0.5f}},     // clip 2: total = 1.0
            {"single_pos",    {3u},         {0.2f}},                   // clip 3: 1-key positive
            {"single_neg",    {3u},         {-0.25f}},                 // clip 4: 1-key nonpositive
            {"mixed_zero",    {0u, 2u, 1u}, {0.5f, 0.0f, 1.25f}},      // clip 5: middle 0-duration
            {"empty_clip",    {},           {}},                       // clip 6: empty clip
            {"lead_zero",     {2u, 3u, 1u}, {0.0f, 0.5f, 0.5f}},       // clip 7: leading 0-duration
            {"trail_zero",    {2u, 3u, 1u}, {0.5f, 0.5f, 0.0f}},       // clip 8: trailing 0-duration
        });

    // 1. Exact key timing & sub-millisecond duration (< 0.001f must NOT be clamped to 0.001f).
    const double submsTotal = pp::clipPositiveDuration(m.clips[0]);
    require(nearDouble(submsTotal, 0.25 + static_cast<double>(0.0005f) + 0.5),
            "sub-ms clip duration must not apply 0.001f floor");

    {
        const auto s0 = pp::sampleClip(m, 0u, 0.0);
        require(s0.animated && s0.hasNextFrame && s0.keyIndex == 0u && s0.nextKeyIndex == 1u &&
                    s0.frameA == 2u && s0.frameB == 3u && s0.mix == 0.0f,
                "clip0 t=0 sample");

        const auto sMid0 = pp::sampleClip(m, 0u, 0.125);
        require(sMid0.keyIndex == 0u && sMid0.frameA == 2u && sMid0.frameB == 3u &&
                    nearFloat(sMid0.mix, 0.5f),
                "clip0 key0 midpoint");

        const auto sStart1 = pp::sampleClip(m, 0u, 0.25);
        require(sStart1.keyIndex == 1u && sStart1.nextKeyIndex == 2u &&
                    sStart1.frameA == 3u && sStart1.frameB == 1u && sStart1.mix == 0.0f,
                "clip0 exact boundary into sub-ms key1");

        const auto sMid1 = pp::sampleClip(m, 0u, 0.25 + 0.5 * static_cast<double>(0.0005f));
        require(sMid1.keyIndex == 1u && sMid1.frameA == 3u && sMid1.frameB == 1u &&
                    nearFloat(sMid1.mix, 0.5f),
                "clip0 sub-ms key1 midpoint must be 0.5");

        const auto sWrapKey = pp::sampleClip(m, 0u, 0.25 + static_cast<double>(0.0005f) + 0.25);
        require(sWrapKey.keyIndex == 2u && sWrapKey.nextKeyIndex == 0u &&
                    sWrapKey.frameA == 1u && sWrapKey.frameB == 2u && nearFloat(sWrapKey.mix, 0.5f),
                "clip0 last key wraps nextKey to 0 in Loop");

        const auto sCycle = pp::sampleClip(m, 0u, submsTotal);
        require(sCycle.keyIndex == 0u && sCycle.frameA == 2u && sCycle.frameB == 3u && sCycle.mix == 0.0f,
                "clip0 exact cycle wrap");
    }

    // 2. FP boundary 1 ULP below total must stay on last key -> key 0 and never fall back to frame 0.
    {
        const double total1 = pp::clipPositiveDuration(m.clips[1]);
        const double justBeforeWrap = std::nextafter(total1, 0.0);
        const auto sEnd = pp::sampleClip(m, 1u, justBeforeWrap);
        require(sEnd.animated && sEnd.hasNextFrame && sEnd.keyIndex == 2u && sEnd.nextKeyIndex == 0u &&
                    sEnd.frameA == 1u && sEnd.frameB == 2u && sEnd.mix >= 0.999f && sEnd.mix <= 1.0f,
                "1 ULP below loop total must remain on last key without snapping to frame 0");
        const auto sAtWrap = pp::sampleClip(m, 1u, total1);
        require(sAtWrap.keyIndex == 0u && sAtWrap.frameA == 2u && sAtWrap.frameB == 3u && sAtWrap.mix == 0.0f,
                "exact loop total must wrap cleanly to key 0");
    }

    // 3. Negative & non-finite seconds must never produce negative mix or snap to frame 0.
    {
        const auto sNeg = pp::sampleClip(m, 2u, -0.25);
        require(sNeg.animated && sNeg.hasNextFrame && sNeg.keyIndex == 2u && sNeg.nextKeyIndex == 0u &&
                    sNeg.frameA == 1u && sNeg.frameB == 2u && nearFloat(sNeg.mix, 0.5f),
                "Loop negative seconds wraps periodically into [0, total)");

        const auto sTinyNeg = pp::sampleClip(m, 2u, -1e-30);
        require(sTinyNeg.keyIndex == 0u && sTinyNeg.frameA == 2u && sTinyNeg.frameB == 3u &&
                    sTinyNeg.mix == 0.0f && !std::signbit(sTinyNeg.keyElapsed),
                "Loop tiny negative seconds rounding to total wraps to 0");

        const auto sNegZero = pp::sampleClip(m, 2u, -0.0);
        require(sNegZero.keyIndex == 0u && sNegZero.frameA == 2u && sNegZero.mix == 0.0f &&
                    !std::signbit(sNegZero.keyElapsed),
                "Loop -0.0 canonicalizes to +0.0");

        for (double bad : {std::numeric_limits<double>::quiet_NaN(),
                           -std::numeric_limits<double>::infinity(),
                           std::numeric_limits<double>::infinity()}) {
            const auto sBad = pp::sampleClip(m, 2u, bad);
            require(sBad.animated && sBad.keyIndex == 0u && sBad.frameA == 2u &&
                        std::isfinite(sBad.mix) && sBad.mix == 0.0f,
                    "Loop non-finite seconds safely lands on clip key 0");
        }
    }

    // 4. Stock Clamp / one-shot wrap rule (00501783..00501791): holds final key with frameB cleared & mix=0.
    {
        const pp::PlaybackOptions clampOpts{pp::ClipWrapMode::Clamp, true, 0u};
        const auto cNeg = pp::sampleClip(m, 2u, -0.5, clampOpts);
        require(cNeg.keyIndex == 0u && cNeg.nextKeyIndex == 1u && cNeg.frameA == 2u &&
                    cNeg.frameB == 3u && cNeg.mix == 0.0f && cNeg.hasNextFrame,
                "Clamp negative seconds clamps to key 0");

        const auto cMid0 = pp::sampleClip(m, 2u, 0.125, clampOpts);
        require(cMid0.keyIndex == 0u && cMid0.nextKeyIndex == 1u && cMid0.frameA == 2u &&
                    cMid0.frameB == 3u && nearFloat(cMid0.mix, 0.5f) && cMid0.hasNextFrame,
                "Clamp key 0 interpolates toward key 1");

        const auto cMid1 = pp::sampleClip(m, 2u, 0.375, clampOpts);
        require(cMid1.keyIndex == 1u && cMid1.nextKeyIndex == 2u && cMid1.frameA == 3u &&
                    cMid1.frameB == 1u && nearFloat(cMid1.mix, 0.5f) && cMid1.hasNextFrame,
                "Clamp key 1 interpolates toward last key");

        for (double tHold : {0.5, 0.75, 1.0, 10.0, std::numeric_limits<double>::infinity()}) {
            const auto cHold = pp::sampleClip(m, 2u, tHold, clampOpts);
            require(cHold.animated && !cHold.hasNextFrame && cHold.keyIndex == 2u &&
                        cHold.nextKeyIndex == 2u && cHold.frameA == 1u && cHold.frameB == 1u &&
                        cHold.mix == 0.0f,
                    "Clamp on/after final key holds last key with mix=0 and no wrap to key 0");
        }

        const auto cNan = pp::sampleClip(m, 2u, std::numeric_limits<double>::quiet_NaN(), clampOpts);
        require(cNan.keyIndex == 0u && cNan.frameA == 2u && cNan.mix == 0.0f,
                "Clamp NaN clamps to key 0");
    }

    // 5. Stock interpolation disable toggle ([renderCtx+0xA0] == 0 at 005017F5).
    {
        const pp::PlaybackOptions noInterp{pp::ClipWrapMode::Loop, false, 0u};
        const auto sNoInterp = pp::sampleClip(m, 2u, 0.125, noInterp);
        require(sNoInterp.animated && !sNoInterp.hasNextFrame && sNoInterp.keyIndex == 0u &&
                    sNoInterp.nextKeyIndex == 0u && sNoInterp.frameA == 2u &&
                    sNoInterp.frameB == 2u && sNoInterp.mix == 0.0f,
                "interpolate=false clears next frame and zeroes mix");

        pp::Canvas cKey0(128, 128), cNoInterp(128, 128), cInterp(128, 128);
        cKey0.draw(m, 2u, 0.0, 0.0f);
        cNoInterp.draw(m, 2u, 0.125, 0.0f, noInterp);
        cInterp.draw(m, 2u, 0.125, 0.0f);
        require(cNoInterp.pixels == cKey0.pixels && cNoInterp.depth == cKey0.depth,
                "Canvas::draw with interpolate=false must match exact key frameA");
        require(cInterp.pixels != cKey0.pixels,
                "Canvas::draw with interpolate=true at midpoint must differ from key start");
    }

    // 6. Single-key clips (positive & non-positive durations), mixed zero-duration key, empty & out-of-range fallback.
    {
        const auto spLoop = pp::sampleClip(m, 3u, 0.1, {pp::ClipWrapMode::Loop, true, 0u});
        require(spLoop.animated && spLoop.keyIndex == 0u && spLoop.nextKeyIndex == 0u &&
                    spLoop.frameA == 3u && spLoop.frameB == 3u && spLoop.hasNextFrame &&
                    nearFloat(spLoop.mix, 0.5f),
                "1-key positive Loop wraps key 0 -> key 0");
        const auto spClamp = pp::sampleClip(m, 3u, 0.1, {pp::ClipWrapMode::Clamp, true, 0u});
        require(spClamp.animated && !spClamp.hasNextFrame && spClamp.keyIndex == 0u &&
                    spClamp.frameA == 3u && spClamp.frameB == 3u && spClamp.mix == 0.0f,
                "1-key positive Clamp holds key 0 with mix=0");

        const auto snLoop = pp::sampleClip(m, 4u, 0.5, {pp::ClipWrapMode::Loop, true, 0u});
        const auto snClamp = pp::sampleClip(m, 4u, 0.5, {pp::ClipWrapMode::Clamp, true, 0u});
        require(snLoop.animated && !snLoop.hasNextFrame && snLoop.frameA == 3u &&
                    snLoop.frameB == 3u && snLoop.mix == 0.0f,
                "1-key nonpositive Loop holds key 0 (never frame 0)");
        require(snClamp.animated && !snClamp.hasNextFrame && snClamp.frameA == 3u &&
                    snClamp.frameB == 3u && snClamp.mix == 0.0f,
                "1-key nonpositive Clamp holds key 0 (never frame 0)");

        require(nearDouble(pp::clipPositiveDuration(m.clips[5]), 1.75),
                "mixed zero-duration clip total excludes 0.0f key");
        const auto mz0 = pp::sampleClip(m, 5u, 0.25);
        const auto mz1 = pp::sampleClip(m, 5u, 0.5);
        const auto mz2 = pp::sampleClip(m, 5u, 1.125);
        require(mz0.keyIndex == 0u && mz0.nextKeyIndex == 1u && mz0.frameA == 0u &&
                    mz0.frameB == 2u && nearFloat(mz0.mix, 0.5f),
                "mixed zero-duration key 0 interpolates toward key 1");
        require(mz1.keyIndex == 2u && mz1.nextKeyIndex == 0u && mz1.frameA == 1u &&
                    mz1.frameB == 0u && mz1.mix == 0.0f,
                "mixed zero-duration skips 0-second key 1 at t=0.5");
        require(mz2.keyIndex == 2u && mz2.nextKeyIndex == 0u && mz2.frameA == 1u &&
                    mz2.frameB == 0u && nearFloat(mz2.mix, 0.5f),
                "mixed zero-duration key 2 midpoint wraps toward key 0");

        const auto emptyFallback = pp::sampleClip(m, 6u, 0.5, {pp::ClipWrapMode::Loop, true, 2u});
        require(!emptyFallback.animated && !emptyFallback.hasNextFrame &&
                    emptyFallback.frameA == 2u && emptyFallback.frameB == 2u && emptyFallback.mix == 0.0f,
                "empty clip falls back to staticFrame");
        const auto oorFallback = pp::sampleClip(m, 99u, 0.5, {pp::ClipWrapMode::Loop, true, 99u});
        require(!oorFallback.animated && oorFallback.frameA == 0u && oorFallback.frameB == 0u,
                "out-of-range clip and staticFrame fall back safely to frame 0");

        // Leading & trailing zero-duration keys in both Loop and Clamp.
        const auto lzLoop = pp::sampleClip(m, 7u, 0.25, {pp::ClipWrapMode::Loop, true, 0u});
        const auto lzClampMid = pp::sampleClip(m, 7u, 0.25, {pp::ClipWrapMode::Clamp, true, 0u});
        const auto lzClampEnd = pp::sampleClip(m, 7u, 0.75, {pp::ClipWrapMode::Clamp, true, 0u});
        require(lzLoop.animated && lzLoop.hasNextFrame && lzLoop.keyIndex == 1u &&
                    lzLoop.nextKeyIndex == 2u && lzLoop.frameA == 3u && lzLoop.frameB == 1u &&
                    nearFloat(lzLoop.mix, 0.5f),
                "leading zero-duration Loop skips key 0 into key 1");
        require(lzClampMid.animated && lzClampMid.hasNextFrame && lzClampMid.keyIndex == 1u &&
                    lzClampMid.nextKeyIndex == 2u && lzClampMid.frameA == 3u && lzClampMid.frameB == 1u &&
                    nearFloat(lzClampMid.mix, 0.5f),
                "leading zero-duration Clamp skips key 0 into key 1");
        require(lzClampEnd.animated && !lzClampEnd.hasNextFrame && lzClampEnd.keyIndex == 2u &&
                    lzClampEnd.nextKeyIndex == 2u && lzClampEnd.frameA == 1u && lzClampEnd.frameB == 1u &&
                    lzClampEnd.mix == 0.0f,
                "leading zero-duration Clamp holds final key");

        const auto tzLoop = pp::sampleClip(m, 8u, 0.75, {pp::ClipWrapMode::Loop, true, 0u});
        const auto tzClampMid = pp::sampleClip(m, 8u, 0.75, {pp::ClipWrapMode::Clamp, true, 0u});
        const auto tzClampEnd = pp::sampleClip(m, 8u, 1.0, {pp::ClipWrapMode::Clamp, true, 0u});
        require(tzLoop.animated && tzLoop.hasNextFrame && tzLoop.keyIndex == 1u &&
                    tzLoop.nextKeyIndex == 2u && tzLoop.frameA == 3u && tzLoop.frameB == 1u &&
                    nearFloat(tzLoop.mix, 0.5f),
                "trailing zero-duration Loop interpolates key 1 toward key 2");
        require(tzClampMid.animated && tzClampMid.hasNextFrame && tzClampMid.keyIndex == 1u &&
                    tzClampMid.nextKeyIndex == 2u && tzClampMid.frameA == 3u && tzClampMid.frameB == 1u &&
                    nearFloat(tzClampMid.mix, 0.5f),
                "trailing zero-duration Clamp interpolates key 1 toward key 2");
        require(tzClampEnd.animated && !tzClampEnd.hasNextFrame && tzClampEnd.keyIndex == 2u &&
                    tzClampEnd.nextKeyIndex == 2u && tzClampEnd.frameA == 1u && tzClampEnd.frameB == 1u &&
                    tzClampEnd.mix == 0.0f && tzClampEnd.keyElapsed == 0.0,
                "trailing zero-duration Clamp holds final key with zero elapsed");
    }

    // 7. advanceClipTime helper checks.
    {
        const double wrapped = pp::advanceClipTime(0.9, 0.25, m, 2u, pp::ClipWrapMode::Loop);
        require(nearDouble(wrapped, 0.15), "advanceClipTime Loop wraps modulo clip duration");
        const double clamped = pp::advanceClipTime(0.9, 0.25, m, 2u, pp::ClipWrapMode::Clamp);
        require(nearDouble(clamped, 1.0), "advanceClipTime Clamp stops at total duration");
        require(pp::advanceClipTime(-1.0, -0.5, m, 2u, pp::ClipWrapMode::Loop) == 0.0,
                "advanceClipTime clamps negative current/delta");
        require(pp::advanceClipTime(0.2, 0.1, m, 99u) == 0.0,
                "advanceClipTime returns 0 on static/out-of-range clip");

        // Large Loop deltas must wrap before accumulation so base phase is preserved.
        const double largeDeltaLoop = pp::advanceClipTime(0.25, 1e16, m, 2u, pp::ClipWrapMode::Loop);
        require(largeDeltaLoop == 0.25,
                "advanceClipTime Loop preserves base phase across large integer-cycle delta");
        const double maxDeltaLoop = pp::advanceClipTime(
            0.25, std::numeric_limits<double>::max(), m, 2u, pp::ClipWrapMode::Loop);
        require(maxDeltaLoop == 0.25,
                "advanceClipTime Loop preserves base phase across DBL_MAX delta");

        // Wrap-boundary precision: stepping just past total must not lose sub-ULP overshoot to 0.
        const double nearEnd = std::nextafter(1.0, 0.0);
        const double tinyOvershoot = pp::advanceClipTime(nearEnd, 2e-16, m, 2u, pp::ClipWrapMode::Loop);
        const double expectedOvershoot = 2e-16 - (1.0 - nearEnd);
        require(tinyOvershoot > 0.0 && nearDouble(tinyOvershoot, expectedOvershoot, 1e-20),
                "advanceClipTime Loop preserves sub-ULP overshoot across wrap boundary");

        // Sum rounding up to exact total must still wrap cleanly to +0.0.
        const double tinyBase = 0.25 * std::numeric_limits<double>::epsilon();
        const double roundedWrap = pp::advanceClipTime(tinyBase, nearEnd, m, 2u, pp::ClipWrapMode::Loop);
        require(roundedWrap == 0.0 && !std::signbit(roundedWrap),
                "advanceClipTime Loop wraps sum rounding to total into +0.0");

        // Clamp +inf consistency with sampleClip and monotonicity against large finite values.
        const double posInf = std::numeric_limits<double>::infinity();
        const double nanVal = std::numeric_limits<double>::quiet_NaN();
        require(pp::advanceClipTime(posInf, 0.0, m, 2u, pp::ClipWrapMode::Clamp) == 1.0,
                "advanceClipTime Clamp +inf current clamps to total");
        require(pp::advanceClipTime(0.2, posInf, m, 2u, pp::ClipWrapMode::Clamp) == 1.0,
                "advanceClipTime Clamp +inf delta clamps to total");
        require(nearDouble(pp::advanceClipTime(-posInf, 0.2, m, 2u, pp::ClipWrapMode::Clamp), 0.2) &&
                    nearDouble(pp::advanceClipTime(0.2, -posInf, m, 2u, pp::ClipWrapMode::Clamp), 0.2) &&
                    nearDouble(pp::advanceClipTime(nanVal, 0.2, m, 2u, pp::ClipWrapMode::Clamp), 0.2) &&
                    nearDouble(pp::advanceClipTime(0.2, nanVal, m, 2u, pp::ClipWrapMode::Clamp), 0.2),
                "advanceClipTime Clamp sanitizes -inf and NaN without corrupting finite operand");
    }

    // 8. Canvas::draw end-to-end: frameA groupBytes visibility during interpolation (00501832..0050183C),
    // Clamp hold vs Loop wrap, and Loop negative-time periodicity.
    {
        auto twoGroupVerts = [](float yOffset) {
            return std::vector<pp::Point>{
                {0.f, -2.f + yOffset, -1.f}, {0.f,  0.f + yOffset, -1.f},
                {0.f,  0.f + yOffset,  1.f}, {0.f, -2.f + yOffset,  1.f},
                {0.f,  1.f + yOffset, -1.f}, {0.f,  3.f + yOffset, -1.f},
                {0.f,  3.f + yOffset,  1.f}, {0.f,  1.f + yOffset,  1.f},
            };
        };
        const std::vector<SynthTri> twoGroupTris{
            {0u, 1u, 2u, 0u}, {0u, 2u, 3u, 0u},
            {4u, 5u, 6u, 1u}, {4u, 6u, 7u, 1u},
        };
        const pp::Model visAnim = buildSyntheticModel(
            twoGroupTris,
            {{0x02u, 0u, "Body"}, {0x02u, 0u, "Addon"}},
            {
                {{kShow, kHide}, twoGroupVerts( 0.0f)},  // frame 0 (unused by clip; centers framing bounds)
                {{kShow, kShow}, twoGroupVerts(-0.25f)}, // frame 1 (Addon visible)
                {{kShow, kHide}, twoGroupVerts( 0.5f)},  // frame 2 (Addon hidden)
            },
            {{"anim", {1u, 2u}, {1.0f, 1.0f}}});

        pp::Canvas staticFrame0(128, 128), atStart(128, 128), atHalf(128, 128);
        pp::Canvas atNearEnd0(128, 128), atKey1(128, 128), loopWrapHalf(128, 128);
        pp::Canvas loopNearWrap(128, 128), loopNegHalf(128, 128), clampPastEnd(128, 128);
        staticFrame0.draw(visAnim, 99u, 0.0, 0.0f, {pp::ClipWrapMode::Loop, true, 0u});
        atStart.draw(visAnim, 0u, 0.0, 0.0f);
        atHalf.draw(visAnim, 0u, 0.5, 0.0f);
        atNearEnd0.draw(visAnim, 0u, 0.99, 0.0f);
        atKey1.draw(visAnim, 0u, 1.0, 0.0f, {pp::ClipWrapMode::Clamp, true, 0u});
        loopWrapHalf.draw(visAnim, 0u, 1.5, 0.0f, {pp::ClipWrapMode::Loop, true, 0u});
        loopNearWrap.draw(visAnim, 0u, 1.99, 0.0f, {pp::ClipWrapMode::Loop, true, 0u});
        loopNegHalf.draw(visAnim, 0u, -0.5, 0.0f, {pp::ClipWrapMode::Loop, true, 0u});
        clampPastEnd.draw(visAnim, 0u, 1.5, 0.0f, {pp::ClipWrapMode::Clamp, true, 0u});

        const std::size_t pxStart = countDrawnPixels(atStart);
        const std::size_t pxHalf = countDrawnPixels(atHalf);
        const std::size_t pxNearEnd0 = countDrawnPixels(atNearEnd0);
        const std::size_t pxKey1 = countDrawnPixels(atKey1);
        const std::size_t pxWrapHalf = countDrawnPixels(loopWrapHalf);
        const std::size_t pxNearWrap = countDrawnPixels(loopNearWrap);
        require(pxHalf > pxWrapHalf + 500u,
                "mid-interpolation groupBytes visibility must follow frameA (not frameB)");
        for (std::size_t i = 0; i < loopWrapHalf.depth.size(); ++i) {
            if (loopWrapHalf.depth[i] > -1e29f) {
                require(atHalf.depth[i] == loopWrapHalf.depth[i] &&
                            atHalf.pixels[i] == loopWrapHalf.pixels[i],
                        "mid-interpolation Body geometry must match across frameA/frameB swap");
            }
        }
        require(pxNearEnd0 > pxKey1 + 500u,
                "high-mix (0.99) groupBytes visibility must still follow frameA until key advance");
        require(pxStart > pxNearWrap + 500u,
                "high-mix (0.99) wrap groupBytes visibility must keep frameA hidden until wrap");
        require(atHalf.pixels != staticFrame0.pixels && loopWrapHalf.pixels != staticFrame0.pixels,
                "animated clip must not fall back to unused frame 0");
        require(atHalf.pixels != atStart.pixels && atHalf.pixels != atKey1.pixels,
                "mid-interpolation must render distinct vertices between key frames");
        require(loopNegHalf.pixels == loopWrapHalf.pixels && loopNegHalf.depth == loopWrapHalf.depth,
                "Loop negative seconds must match wrapped positive cycle pixels/depth");
        require(clampPastEnd.pixels == atKey1.pixels && clampPastEnd.depth == atKey1.depth,
                "Clamp past final key start must hold exact final key pose without wrapping");
        require(loopWrapHalf.pixels != clampPastEnd.pixels,
                "Loop last-key wrap must interpolate back toward key 0 unlike Clamp hold");

        // Any nonzero groupBytes value (e.g. 0xFF, matching 00501838 cmp byte, 0) keeps group visible.
        const pp::Model visNonOne = buildSyntheticModel(
            twoGroupTris,
            {{0x02u, 0u, "Body"}, {0x02u, 0u, "Addon"}},
            {
                {{kShow, kHide}, twoGroupVerts( 0.0f)},
                {{kShow, static_cast<std::uint8_t>(0xFFu)}, twoGroupVerts(-0.25f)},
                {{kShow, kHide}, twoGroupVerts( 0.5f)},
            },
            {{"anim", {1u, 2u}, {1.0f, 1.0f}}});
        pp::Canvas nonOneHalf(128, 128);
        nonOneHalf.draw(visNonOne, 0u, 0.5, 0.0f);
        require(nonOneHalf.pixels == atHalf.pixels && nonOneHalf.depth == atHalf.depth,
                "nonzero groupBytes != 1 must be treated as visible during interpolation");
    }
}

void verifyCorpusClipPlaybackAllClips(const pp::Model& m,
                                      std::uint64_t& nonzeroStartClips,
                                      std::uint64_t& singleKeyClips) {
    for (unsigned ci = 0; ci < m.clips.size(); ++ci) {
        const pp::Clip& c = m.clips[ci];
        if (c.keys.empty()) continue;
        if (c.keys[0] != 0u) ++nonzeroStartClips;
        if (c.keys.size() == 1u) ++singleKeyClips;

        const double total = pp::clipPositiveDuration(c);
        require(total > 0.0 && std::isfinite(total), "corpus clip positive total duration");

        const auto sStart = pp::sampleClip(m, ci, 0.0, {pp::ClipWrapMode::Loop, true, 0u});
        require(sStart.animated && sStart.keyIndex == 0u && sStart.frameA == c.keys[0] &&
                    sStart.mix == 0.0f,
                "corpus clip t=0 start");

        double cursor = 0.0;
        for (std::size_t ki = 0; ki < c.keys.size(); ++ki) {
            const double dur = static_cast<double>(c.duration[ki]);
            require(dur > 0.0 && std::isfinite(dur), "corpus key duration positive");
            const double tMid = cursor + 0.5 * dur;
            const std::size_t expectedLoopNext = (ki + 1u == c.keys.size()) ? 0u : (ki + 1u);

            const auto sLoop = pp::sampleClip(m, ci, tMid, {pp::ClipWrapMode::Loop, true, 0u});
            require(sLoop.animated && sLoop.hasNextFrame && sLoop.keyIndex == ki &&
                        sLoop.nextKeyIndex == expectedLoopNext && sLoop.frameA == c.keys[ki] &&
                        sLoop.frameB == c.keys[expectedLoopNext] && nearFloat(sLoop.mix, 0.5f, 1e-4f),
                    "corpus clip Loop key midpoint");

            const auto sClamp = pp::sampleClip(m, ci, tMid, {pp::ClipWrapMode::Clamp, true, 0u});
            if (ki + 1u < c.keys.size()) {
                require(sClamp.animated && sClamp.hasNextFrame && sClamp.keyIndex == ki &&
                            sClamp.nextKeyIndex == ki + 1u && sClamp.frameA == c.keys[ki] &&
                            sClamp.frameB == c.keys[ki + 1u] && nearFloat(sClamp.mix, 0.5f, 1e-4f),
                        "corpus clip Clamp interior key midpoint");
            } else {
                require(sClamp.animated && !sClamp.hasNextFrame && sClamp.keyIndex == ki &&
                            sClamp.nextKeyIndex == ki && sClamp.frameA == c.keys[ki] &&
                            sClamp.frameB == c.keys[ki] && sClamp.mix == 0.0f,
                        "corpus clip Clamp final key holds without wrap");
            }
            cursor += dur;
        }

        const auto sNearEnd = pp::sampleClip(m, ci, std::nextafter(total, 0.0), {pp::ClipWrapMode::Loop, true, 0u});
        require(sNearEnd.animated && sNearEnd.hasNextFrame &&
                    sNearEnd.keyIndex == c.keys.size() - 1u && sNearEnd.nextKeyIndex == 0u &&
                    sNearEnd.frameA == c.keys.back() && sNearEnd.frameB == c.keys.front() &&
                    sNearEnd.mix >= 0.99f && sNearEnd.mix <= 1.0f,
                "corpus clip 1 ULP before wrap stays on last key");

        const auto sWrap1 = pp::sampleClip(m, ci, total, {pp::ClipWrapMode::Loop, true, 0u});
        const auto sWrap2 = pp::sampleClip(m, ci, 2.0 * total, {pp::ClipWrapMode::Loop, true, 0u});
        require(sWrap1.keyIndex == 0u && sWrap1.frameA == c.keys[0] && sWrap1.mix == 0.0f &&
                    sWrap2.keyIndex == 0u && sWrap2.frameA == c.keys[0] && sWrap2.mix == 0.0f,
                "corpus clip multi-cycle wrap");

        const double lastDur = static_cast<double>(c.duration.back());
        const auto sNeg = pp::sampleClip(m, ci, -0.5 * lastDur, {pp::ClipWrapMode::Loop, true, 0u});
        require(sNeg.keyIndex == c.keys.size() - 1u && sNeg.frameA == c.keys.back() &&
                    sNeg.frameB == c.keys.front() && nearFloat(sNeg.mix, 0.5f, 1e-4f),
                "corpus clip negative time wraps cleanly");

        const auto sClampPast = pp::sampleClip(m, ci, total + 1.0, {pp::ClipWrapMode::Clamp, true, 0u});
        require(sClampPast.animated && !sClampPast.hasNextFrame &&
                    sClampPast.keyIndex == c.keys.size() - 1u &&
                    sClampPast.frameA == c.keys.back() && sClampPast.frameB == c.keys.back() &&
                    sClampPast.mix == 0.0f,
                "corpus clip Clamp past total holds final key");

        const auto sNoInterp = pp::sampleClip(
            m, ci, 0.5 * static_cast<double>(c.duration[0]), {pp::ClipWrapMode::Loop, false, 0u});
        require(sNoInterp.animated && !sNoInterp.hasNextFrame && sNoInterp.keyIndex == 0u &&
                    sNoInterp.frameA == c.keys[0] && sNoInterp.frameB == c.keys[0] &&
                    sNoInterp.mix == 0.0f,
                "corpus clip interpolate=false");
    }
}

unsigned findClipIndexByName(const pp::Model& m, const std::string& name) {
    for (unsigned i = 0; i < m.clips.size(); ++i) {
        if (m.clips[i].name == name) return i;
    }
    throw std::runtime_error("expected corpus clip missing: " + name);
}

void verifyCorpusNonZeroStartStandClip(const pp::Model& m, unsigned expectedKeys, unsigned expectedKey0) {
    const unsigned standIdx = findClipIndexByName(m, "stand");
    const pp::Clip& stand = m.clips[standIdx];
    require(stand.keys.size() == expectedKeys && stand.keys[0] == expectedKey0,
            "unexpected corpus stand clip key layout");
    const double total = pp::clipPositiveDuration(stand);
    const auto s0 = pp::sampleClip(m, standIdx, 0.0);
    const auto sEnd = pp::sampleClip(m, standIdx, std::nextafter(total, 0.0));
    require(s0.frameA == expectedKey0 && sEnd.frameA == stand.keys.back() && sEnd.frameB == expectedKey0,
            "non-zero stand clip must start/wrap on authored key 0, not frame 0");

    pp::Canvas cStand(128, 128), cStaticKey0(128, 128), cStaticFrame0(128, 128);
    cStand.draw(m, standIdx, 0.0, 0.24f);
    cStaticKey0.draw(m, 9999u, 0.0, 0.24f, {pp::ClipWrapMode::Loop, true, expectedKey0});
    cStaticFrame0.draw(m, 9999u, 0.0, 0.24f, {pp::ClipWrapMode::Loop, true, 0u});
    require(cStand.pixels == cStaticKey0.pixels && cStand.depth == cStaticKey0.depth,
            "stand clip t=0 must match static authored key 0");
    require(cStand.pixels != cStaticFrame0.pixels,
            "non-zero stand clip must differ visually from frame 0");
}

void verifyCorpusTRexPlayback(const pp::Model& m) {
    const unsigned walkIdx = findClipIndexByName(m, "walk");
    const unsigned deathIdx = findClipIndexByName(m, "death");
    const unsigned deadIdx = findClipIndexByName(m, "dead");
    const pp::Clip& walk = m.clips[walkIdx];
    const pp::Clip& death = m.clips[deathIdx];
    const pp::Clip& dead = m.clips[deadIdx];
    require(walk.keys.size() == 16u && death.keys.size() == 56u && dead.keys.size() == 1u,
            "unexpected t_rex clip key counts");

    // Walk: animated across time, exact cycle wrap, and interpolate=false matches t=0.
    const double walkTotal = pp::clipPositiveDuration(walk);
    pp::Canvas w0(128, 128), wStep(128, 128), wWrap(128, 128), wNoInterp(128, 128);
    w0.draw(m, walkIdx, 0.0, 0.24f);
    wStep.draw(m, walkIdx, 0.145, 0.24f);
    wWrap.draw(m, walkIdx, walkTotal, 0.24f);
    wNoInterp.draw(m, walkIdx, 0.5 * static_cast<double>(walk.duration[0]), 0.24f,
                   {pp::ClipWrapMode::Loop, false, 0u});
    require(w0.pixels != wStep.pixels, "t_rex walk must animate between 0 and 0.145s");
    require(w0.pixels == wWrap.pixels && w0.depth == wWrap.depth,
            "t_rex walk at exact cycle total must match t=0");
    require(w0.pixels == wNoInterp.pixels && w0.depth == wNoInterp.depth,
            "t_rex walk with interpolate=false inside key 0 must match t=0");

    // Death: Clamp holds last key without wrapping back to key 0; Loop wraps last key -> key 0.
    double deathLastStart = 0.0;
    for (std::size_t i = 0; i + 1u < death.keys.size(); ++i) {
        deathLastStart += static_cast<double>(death.duration[i]);
    }
    const double deathTotal = pp::clipPositiveDuration(death);
    const double deathLastMid = deathLastStart + 0.5 * static_cast<double>(death.duration.back());
    pp::Canvas dClampStart(128, 128), dClampPast(128, 128), dLoopWrapMid(128, 128);
    dClampStart.draw(m, deathIdx, deathLastStart, 0.24f, {pp::ClipWrapMode::Clamp, true, 0u});
    dClampPast.draw(m, deathIdx, deathTotal + 1.0, 0.24f, {pp::ClipWrapMode::Clamp, true, 0u});
    dLoopWrapMid.draw(m, deathIdx, deathLastMid, 0.24f, {pp::ClipWrapMode::Loop, true, 0u});
    require(dClampPast.pixels == dClampStart.pixels && dClampPast.depth == dClampStart.depth,
            "t_rex death Clamp past end must hold exact final key pose");
    require(death.keys.back() != death.keys.front() && dLoopWrapMid.pixels != dClampPast.pixels,
            "t_rex death Loop wrap must differ from Clamp final-key hold");

    // Dead: 1-key clip matches static authored key frame in both Loop and Clamp.
    pp::Canvas deadLoop(128, 128), deadClamp(128, 128), deadStatic(128, 128);
    deadLoop.draw(m, deadIdx, 10.0, 0.24f, {pp::ClipWrapMode::Loop, true, 0u});
    deadClamp.draw(m, deadIdx, 10.0, 0.24f, {pp::ClipWrapMode::Clamp, true, 0u});
    deadStatic.draw(m, 9999u, 0.0, 0.24f, {pp::ClipWrapMode::Loop, true, dead.keys[0]});
    require(deadLoop.pixels == deadStatic.pixels && deadLoop.depth == deadStatic.depth &&
                deadClamp.pixels == deadStatic.pixels && deadClamp.depth == deadStatic.depth,
            "t_rex 1-key dead clip must render authored key frame");
}

void verifyCorpusCanvasAnchorExclusion(const pp::Model& m, bool expectLowerAnchorZ) {
    const std::size_t vCount = m.frames[0].size();
    std::vector<bool> usedByVisible(vCount, false);
    std::vector<bool> usedByAnchor(vCount, false);
    float visMinZ = std::numeric_limits<float>::infinity();
    float allMinZ = std::numeric_limits<float>::infinity();
    for (const pp::Point& p : m.frames[0]) {
        if (p.z < allMinZ) allMinZ = p.z;
    }
    for (const auto& f : m.faces) {
        const std::uint32_t f0 = m.groupFlags0[f.group];
        const bool isVis = (f0 & 0x02u) != 0u;
        const bool isAnc = (f0 & 0x08u) != 0u;
        for (unsigned idx : f.idx) {
            if (isVis) {
                usedByVisible[idx] = true;
                if (!isAnc && m.frames[0][idx].z < visMinZ) visMinZ = m.frames[0][idx].z;
            }
            if (isAnc) usedByAnchor[idx] = true;
        }
    }
    if (expectLowerAnchorZ) {
        require(visMinZ > allMinZ + 0.5f, "expected dragonfly anchor below visible minZ");
    }

    pp::Model shifted = m;
    std::size_t shiftedVerts = 0;
    for (std::size_t i = 0; i < vCount; ++i) {
        if (usedByAnchor[i] && !usedByVisible[i]) {
            for (auto& fr : shifted.frames) fr[i].z -= 500.f;
            ++shiftedVerts;
        }
    }
    require(shiftedVerts > 0u, "expected dedicated anchor vertices");

    pp::Canvas base(128, 128);
    pp::Canvas moved(128, 128);
    base.draw(m, 0u, 0.0, 0.24f);
    moved.draw(shifted, 0u, 0.0, 0.24f);
    require(countDrawnPixels(base) > 100u, "corpus model must rasterize visible geometry");
    require(base.depth == moved.depth && base.pixels == moved.pixels,
            "corpus anchor vertices must not draw or perturb Canvas framing");
}

void testCorpus(const fs::path& dir) {
    const auto dirStatus = fs::symlink_status(dir);
    require(fs::is_directory(dirStatus) && !fs::is_symlink(dirStatus), "invalid model directory");
    std::uint64_t models = 0, frames = 0, clips = 0, clipKeys = 0, nonposDur = 0;
    std::uint64_t zeroBytes = 0, oneBytes = 0, otherBytes = 0, varyingModels = 0;
    std::uint64_t totalGroups = 0, visibleFlagGroups = 0, hiddenFlagGroups = 0;
    std::uint64_t anchorFlagGroups = 0, nonzeroFlags1 = 0;
    std::uint64_t nonzeroStartClips = 0, singleKeyClips = 0;
    bool sawTRex = false, sawDragonfly = false;
    bool sawGastonia = false, sawUtahraptor = false, sawStyracosaurus = false;
    for (const auto& entry : fs::directory_iterator(dir)) {
        const auto st = entry.symlink_status();
        if (fs::is_symlink(st) || !fs::is_regular_file(st)) continue;
        auto ext = entry.path().extension().string();
        for (char& ch : ext) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        if (ext != ".ssm") continue;

        Reader r(entry.path());
        const pp::Model m(r);
        require(m.frameInfo.size() == m.frames.size() && !m.frames.empty(), "frame metadata alignment");
        require(m.groupNames.size() == m.groupskins.size() && !m.groupNames.empty(), "group alignment");
        require(m.groupFlags0.size() == m.groupNames.size() &&
                    m.groupFlags1.size() == m.groupNames.size(),
                "group flags alignment");
        std::vector<std::size_t> groupFaces(m.groupNames.size(), 0u);
        for (const auto& face : m.faces) {
            require(face.group < m.groupNames.size(), "face group bounds");
            ++groupFaces[face.group];
        }
        for (std::size_t g = 0; g < m.groupNames.size(); ++g) {
            const std::uint32_t f0 = m.groupFlags0[g];
            const std::uint32_t f1 = m.groupFlags1[g];
            ++totalGroups;
            if (f1 != 0u) ++nonzeroFlags1;
            const bool vis = (f0 & 0x02u) != 0u;
            const bool anc = (f0 & 0x08u) != 0u;
            if (vis) ++visibleFlagGroups; else ++hiddenFlagGroups;
            if (anc) ++anchorFlagGroups;
            require(!(vis && anc), "unexpected visible+anchor groupFlags0");
            if (!vis) {
                require(f0 == 0x08u && groupFaces[g] == 2u && m.groupskins[g].empty(),
                        "hidden group must be 2-tri unbound 0x08 anchor");
            }
        }
        auto lowerFile = entry.path().filename().string();
        for (char& ch : lowerFile) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        if (lowerFile == "t_rex.ssm") {
            verifyCorpusCanvasAnchorExclusion(m, false);
            verifyCorpusTRexPlayback(m);
            sawTRex = true;
        } else if (lowerFile == "dragonfly.ssm") {
            verifyCorpusCanvasAnchorExclusion(m, true);
            sawDragonfly = true;
        } else if (lowerFile == "gastonia.ssm") {
            verifyCorpusNonZeroStartStandClip(m, 30u, 30u);
            sawGastonia = true;
        } else if (lowerFile == "utahraptor.ssm") {
            verifyCorpusNonZeroStartStandClip(m, 30u, 26u);
            sawUtahraptor = true;
        } else if (lowerFile == "styrachosaurus.ssm") {
            verifyCorpusNonZeroStartStandClip(m, 20u, 24u);
            sawStyracosaurus = true;
        }
        verifyCorpusClipPlaybackAllClips(m, nonzeroStartClips, singleKeyClips);
        bool varying = false;
        for (std::size_t i = 0; i < m.frameInfo.size(); ++i) {
            const auto& gb = m.frameInfo[i].groupBytes;
            require(gb.size() == m.groupNames.size(), "groupBytes alignment");
            if (i > 0 && gb != m.frameInfo[0].groupBytes) varying = true;
            for (std::uint8_t v : gb) {
                if (v == 0) ++zeroBytes; else if (v == 1) ++oneBytes; else ++otherBytes;
            }
        }
        for (const auto& c : m.clips) {
            require(c.keys.size() == c.duration.size(), "clip key/duration alignment");
            for (unsigned k : c.keys) require(k < m.frames.size(), "clip key bounds");
            for (float d : c.duration) if (d <= 0.0f) ++nonposDur;
            clipKeys += c.keys.size();
        }
        ++models;
        frames += m.frames.size();
        clips += m.clips.size();
        if (varying) ++varyingModels;
    }
    require(models == 113 && frames == 2639 && clips == 240 && nonposDur == 0, "unexpected corpus totals");
    require(totalGroups == 413 && visibleFlagGroups == 251 && hiddenFlagGroups == 162 &&
                anchorFlagGroups == 162 && nonzeroFlags1 == 0,
            "unexpected corpus group flag totals");
    require(sawTRex && sawDragonfly && sawGastonia && sawUtahraptor && sawStyracosaurus,
            "missing expected corpus dinosaur/ambient model");
    std::cout << "models=" << models << " frames=" << frames << " clips=" << clips
              << " clip_keys=" << clipKeys << " nonpositive_durations=" << nonposDur
              << " group_bytes_zero=" << zeroBytes << " group_bytes_one=" << oneBytes
              << " group_bytes_other=" << otherBytes << " varying_models=" << varyingModels
              << " groups=" << totalGroups << " visible_flag_groups=" << visibleFlagGroups
              << " anchor_flag_groups=" << anchorFlagGroups
              << " nonzero_start_clips=" << nonzeroStartClips
              << " single_key_clips=" << singleKeyClips << '\n';
}
} // namespace

int main(int argc, char** argv) {
    try {
        require(argc <= 2, "expected at most one directory argument");
        testSynthetic();
        testCanvasGroupVisibility();
        testClipPlaybackSynthetic();
        if (argc == 2) testCorpus(argv[1]);
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
