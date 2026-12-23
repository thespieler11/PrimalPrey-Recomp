#pragma once

#include "renderer/actor_playback.hpp"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <random>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace pp_test {

namespace detail {

inline std::uint32_t animatedTriangleFloatBits(float v) noexcept {
    std::uint32_t bits = 0u;
    std::memcpy(&bits, &v, sizeof bits);
    return bits;
}

struct AnimatedTriangleByteBuilder {
    std::vector<char> data;
    void u8(std::uint8_t v) { data.push_back(static_cast<char>(v)); }
    void u16(std::uint16_t v) {
        u8(static_cast<std::uint8_t>(v & 0xFFu));
        u8(static_cast<std::uint8_t>(v >> 8u));
    }
    void u32(std::uint32_t v) {
        u16(static_cast<std::uint16_t>(v & 0xFFFFu));
        u16(static_cast<std::uint16_t>(v >> 16u));
    }
    void f32(float v) { u32(animatedTriangleFloatBits(v)); }
    void ascii(std::string_view s) { data.insert(data.end(), s.begin(), s.end()); }
    void fill(std::size_t n) { data.insert(data.end(), n, '\0'); }
    void str(std::string_view s) {
        u16(static_cast<std::uint16_t>(s.size()));
        ascii(s);
    }
};

struct AnimatedTriangleTempGuard {
    std::filesystem::path dir;
    std::filesystem::path file;
    ~AnimatedTriangleTempGuard() {
        std::error_code ec;
        if (!file.empty()) {
            std::filesystem::remove(file, ec);
            ec.clear();
        }
        if (!dir.empty()) {
            std::filesystem::remove(dir, ec);
        }
    }
};

} // namespace detail

inline pp::ActorPlaybackScene makeAnimatedTriangle() {
    namespace fs = std::filesystem;

    const fs::path cwd = fs::current_path();
    const auto nowTicks = static_cast<std::uint64_t>(
        std::chrono::high_resolution_clock::now().time_since_epoch().count());
    std::random_device rd;
    const std::uint64_t seed =
        (static_cast<std::uint64_t>(rd()) << 32u) ^
        static_cast<std::uint64_t>(rd()) ^
        nowTicks;
    std::mt19937_64 rng(seed);

    detail::AnimatedTriangleTempGuard ssmGuard{};
    constexpr int kMaxDirAttempts = 64;
    for (int attempt = 0; attempt < kMaxDirAttempts; ++attempt) {
        std::ostringstream dirName;
        dirName << "pp_synth_tri_" << std::hex << nowTicks
                << '_' << rng() << '_' << std::dec << attempt;
        const fs::path candidate = cwd / dirName.str();
        std::error_code ec;
        if (fs::create_directory(candidate, ec)) {
            ssmGuard.dir = candidate;
            break;
        }
        if (!ec || ec == std::errc::file_exists) {
            continue;
        }
        throw std::runtime_error("failed to create temp fixture directory '" +
                                 candidate.string() + "': " + ec.message());
    }
    if (ssmGuard.dir.empty()) {
        throw std::runtime_error("failed to create unique temp fixture directory for synth_tri.ssm");
    }

    const fs::path ssmPath = ssmGuard.dir / "synth_tri.ssm";
    ssmGuard.file = ssmPath;

    detail::AnimatedTriangleByteBuilder ssm;
    ssm.ascii("SSMO");
    ssm.u32(1u); // version
    ssm.u16(3u); // vertices
    ssm.u16(1u); // triangles
    ssm.u16(1u); // materials
    ssm.u16(2u); // frames
    ssm.u16(1u); // animations (clips)
    ssm.u16(1u); // groups
    ssm.u16(0u); // modelTags

    // Triangle 0 (group 0)
    ssm.u16(0u); ssm.u16(1u); ssm.u16(2u);
    ssm.fill(2u);
    ssm.f32(0.0f); ssm.f32(0.0f);
    ssm.f32(1.0f); ssm.f32(0.0f);
    ssm.f32(0.0f); ssm.f32(1.0f);
    ssm.u16(0u);
    ssm.fill(2u);

    // Material 0
    ssm.fill(4u);
    ssm.str("synth_tri_mat");

    // Frame 0
    ssm.u32(0u); ssm.u32(0u);
    ssm.str("f0");
    ssm.u8(1u); // group 0 visible
    ssm.f32(0.0f); ssm.f32(0.0f); ssm.f32(0.0f);
    ssm.f32(2.0f); ssm.f32(0.0f); ssm.f32(0.0f);
    ssm.f32(0.0f); ssm.f32(2.0f); ssm.f32(0.0f);

    // Frame 1
    ssm.u32(0u); ssm.u32(0u);
    ssm.str("f1");
    ssm.u8(1u); // group 0 visible
    ssm.f32(0.0f); ssm.f32(2.0f); ssm.f32(0.0f);
    ssm.f32(2.0f); ssm.f32(2.0f); ssm.f32(0.0f);
    ssm.f32(0.0f); ssm.f32(6.0f); ssm.f32(0.0f);

    // Clip 0: "stand" (keys [0, 1], durations [1.0s, 1.0s], total 2.0s)
    ssm.u32(0u); ssm.u32(0u);
    ssm.u16(2u);
    ssm.str("stand");
    ssm.u16(0u); ssm.u16(1u);
    ssm.f32(1.0f); ssm.f32(1.0f);

    // Group 0: flags0 bit 0x02 marks visible
    ssm.u32(0x02u);
    ssm.u32(0u);
    ssm.str("body");
    ssm.u16(1u);
    ssm.u16(0u);
    ssm.str("default");
    ssm.u16(0u); // group tags

    {
        std::ofstream out(ssmPath, std::ios::binary | std::ios::trunc);
        if (!out) {
            throw std::runtime_error("failed to open temp fixture file for write: " + ssmPath.string());
        }
        out.write(ssm.data.data(), static_cast<std::streamsize>(ssm.data.size()));
        if (!out) {
            throw std::runtime_error("failed to write temp fixture file: " + ssmPath.string());
        }
    }

    const pp::Matrix world{{
        {0.1f, 0.0f, 0.0f, 0.0f},
        {0.0f, 0.1f, 0.0f, 0.0f},
        {0.0f, 0.0f, 0.1f, 0.0f},
        {0.1f, 0.0f, 0.5f, 1.0f},
    }};

    pp::PlacedModelBatch pmb{};
    pmb.placementIndex = 0u;
    pmb.modelAssetId = 9001u;
    pmb.pass = pp::ModelRenderPass::Opaque;
    pmb.materialLit = true;
    pmb.batch.source = pp::BatchSourceKind::Model;
    pmb.batch.materialGroup = 0u;
    pmb.batch.texture = pp::TextureRef{1u, true, "synth_tri_tex"};
    pmb.batch.world = world;
    pmb.batch.state.vertexColor = pp::VertexColorMode::ModulateRgb;
    pmb.batch.state.cull = pp::CullMode::None;
    pmb.batch.vertices.resize(3u);
    pmb.batch.indices = {0u, 1u, 2u};
    pmb.batch.sourceVertexIndices = {0u, 1u, 2u};

    pp::PlacedModelScene placedScene{};
    placedScene.batches.push_back(std::move(pmb));

    pp::SsmCorpusEntry entry{};
    entry.modelId = 9001u;
    entry.filePath = ssmPath;
    entry.filename = "synth_tri.ssm";
    pp::SsmModelCorpus corpus{};
    corpus.idToEntry.emplace(9001u, 0u);
    corpus.entries.push_back(std::move(entry));

    pp::AnimatedActorSpec spec{};
    spec.placementIndex = 0u;
    spec.modelAssetId = 9001u;
    spec.actorName = "synth_tri_actor";
    spec.speciesName = "SynthTri";
    spec.preferredClipName = "stand";
    spec.playbackOptions.wrap = pp::ClipWrapMode::Loop;
    spec.playbackOptions.interpolate = true;

    pp::ActorPlaybackScene playback = pp::ActorPlaybackScene::build(
        placedScene, corpus, {spec}, pp::ActorLightingParams{});
    if (!placedScene.batches.empty()) {
        throw std::runtime_error("makeAnimatedTriangle: expected placedScene.batches to be consumed");
    }
    if (playback.actorCount() != 1u || playback.animatedActorCount() != 1u) {
        throw std::runtime_error("makeAnimatedTriangle: expected 1 animated actor");
    }
    if (playback.uniqueModelsCached() != 1u || playback.diskReadsAtBuild() != 1u) {
        throw std::runtime_error("makeAnimatedTriangle: expected 1 cached model and 1 disk read");
    }
    if (playback.actors()[0].clip.resolvedName != "stand") {
        throw std::runtime_error("makeAnimatedTriangle: expected resolved clip name 'stand'");
    }

    return playback;
}

} // namespace pp_test
