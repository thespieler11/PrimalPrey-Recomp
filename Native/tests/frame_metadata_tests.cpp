#include "assets.hpp"
#include <array>
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <iostream>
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

    const std::vector<std::string> gNames{"grp_0", "", "grp_2"};
    for (std::size_t i = 0; i < 3; ++i) {
        b.zero(8); b.str(gNames[i]);
        if (i == 0) { b.u16(1); b.u16(0); b.str("skin0"); } else { b.u16(0); }
        if (i == 2) { b.u16(1); b.u8(0); b.str("k"); b.str("v"); } else { b.u16(0); }
    }

    Reader good(b.bytes);
    const pp::Model m(good);
    require(m.frames.size() == 3 && m.frameInfo.size() == 3, "frame count");
    require(m.groupskins.size() == 3 && m.groupNames == gNames, "group names");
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

void testCorpus(const fs::path& dir) {
    const auto dirStatus = fs::symlink_status(dir);
    require(fs::is_directory(dirStatus) && !fs::is_symlink(dirStatus), "invalid model directory");
    std::uint64_t models = 0, frames = 0, clips = 0, clipKeys = 0, nonposDur = 0;
    std::uint64_t zeroBytes = 0, oneBytes = 0, otherBytes = 0, varyingModels = 0;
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
        for (const auto& face : m.faces) require(face.group < m.groupNames.size(), "face group bounds");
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
    std::cout << "models=" << models << " frames=" << frames << " clips=" << clips
              << " clip_keys=" << clipKeys << " nonpositive_durations=" << nonposDur
              << " group_bytes_zero=" << zeroBytes << " group_bytes_one=" << oneBytes
              << " group_bytes_other=" << otherBytes << " varying_models=" << varyingModels << '\n';
}
} // namespace

int main(int argc, char** argv) {
    try {
        require(argc <= 2, "expected at most one directory argument");
        testSynthetic();
        if (argc == 2) testCorpus(argv[1]);
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
