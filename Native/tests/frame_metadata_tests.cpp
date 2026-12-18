#include "render.hpp"
#include <array>
#include <cctype>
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
    bool sawTRex = false, sawDragonfly = false;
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
            sawTRex = true;
        } else if (lowerFile == "dragonfly.ssm") {
            verifyCorpusCanvasAnchorExclusion(m, true);
            sawDragonfly = true;
        }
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
    require(models == 113 && frames == 2639 && clips == 240, "unexpected corpus totals");
    require(totalGroups == 413 && visibleFlagGroups == 251 && hiddenFlagGroups == 162 &&
                anchorFlagGroups == 162 && nonzeroFlags1 == 0,
            "unexpected corpus group flag totals");
    require(sawTRex && sawDragonfly, "missing t_rex or dragonfly corpus model");
    std::cout << "models=" << models << " frames=" << frames << " clips=" << clips
              << " clip_keys=" << clipKeys << " nonpositive_durations=" << nonposDur
              << " group_bytes_zero=" << zeroBytes << " group_bytes_one=" << oneBytes
              << " group_bytes_other=" << otherBytes << " varying_models=" << varyingModels
              << " groups=" << totalGroups << " visible_flag_groups=" << visibleFlagGroups
              << " anchor_flag_groups=" << anchorFlagGroups << '\n';
}
} // namespace

int main(int argc, char** argv) {
    try {
        require(argc <= 2, "expected at most one directory argument");
        testSynthetic();
        testCanvasGroupVisibility();
        if (argc == 2) testCorpus(argv[1]);
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
