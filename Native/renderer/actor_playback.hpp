#pragma once

// <winuser.h> (pulled in by <windows.h> / <d3d11.h>) defines DrawState as
// DrawStateA/DrawStateW, which collides with pp::DrawState in core/scene.hpp.
#ifdef DrawState
#undef DrawState
#endif

#include "assets.hpp"
#include "core/bounds.hpp"
#include "core/playback.hpp"
#include "core/scene.hpp"
#include "renderer/placed_models.hpp"
#ifdef DrawState
#undef DrawState
#endif

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <initializer_list>
#include <iomanip>
#include <ios>
#include <limits>
#include <optional>
#include <ostream>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace pp {

struct ActorLightingParams {
    Point toLightDirection{0.f, 1.f, 0.f};
    std::array<float, 3> diffuseRgb{1.f, 1.f, 1.f};
    std::array<float, 3> ambientRgb{0.60f, 0.62f, 0.65f};
    float diffuseWeight = 0.42f;
};

struct AnimatedActorSpec {
    std::size_t placementIndex = 0u;
    std::size_t rawPlacementIndex = 0u;
    std::size_t huntSpawnIndex = 0u;
    std::uint32_t modelAssetId = 0u;
    std::string actorName;
    std::string speciesName;
    std::string ssmFilename;
    // Preferred clip name (e.g. Dinosaurs.sss Animstand: "stand" or "fly" for Quetzalcoatlus).
    std::string preferredClipName;
    bool isFlyer = false;
    PlaybackOptions playbackOptions{};
};

struct ActorClipSelection {
    std::optional<unsigned> clipIndex;
    std::string requestedName;
    std::string resolvedName = "static_frame0";
    double totalDuration = 0.0;
};

namespace detail {
namespace actor_playback {

template <class T>
constexpr T minVal(T a, T b) noexcept {
    return (b < a) ? b : a;
}

template <class T>
constexpr T maxVal(T a, T b) noexcept {
    return (a < b) ? b : a;
}

inline char asciiLower(char c) noexcept {
    if (c >= 'A' && c <= 'Z') {
        return static_cast<char>(c - 'A' + 'a');
    }
    return c;
}

inline std::string_view trimAsciiSpaces(std::string_view s) noexcept {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) {
        s.remove_prefix(1u);
    }
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t')) {
        s.remove_suffix(1u);
    }
    return s;
}

inline bool equalsIgnoreCaseAscii(std::string_view a, std::string_view b) noexcept {
    if (a.size() != b.size()) {
        return false;
    }
    for (std::size_t i = 0u; i < a.size(); ++i) {
        if (asciiLower(a[i]) != asciiLower(b[i])) {
            return false;
        }
    }
    return true;
}

inline bool isUsableClipName(std::string_view name) noexcept {
    const std::string_view trimmed = trimAsciiSpaces(name);
    return !trimmed.empty() &&
           !equalsIgnoreCaseAscii(trimmed, "none") &&
           !equalsIgnoreCaseAscii(trimmed, "xxx");
}

inline std::uint32_t floatBits(float v) noexcept {
    std::uint32_t bits = 0u;
    std::memcpy(&bits, &v, sizeof bits);
    return bits;
}

inline float clamp01(float v) noexcept {
    if (!(v > 0.f)) return 0.f;
    if (v > 1.f) return 1.f;
    return v;
}

inline std::uint8_t floatToByte(float v) noexcept {
    const float c = clamp01(v);
    const long iv = std::lround(c * 255.f);
    if (iv < 0L) return 0u;
    if (iv > 255L) return 255u;
    return static_cast<std::uint8_t>(iv);
}

struct Vec3d {
    double x = 0.0;
    double y = 0.0;
    double z = 0.0;
};

inline double dot3d(Vec3d a, Vec3d b) noexcept {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

inline Vec3d cross3d(Vec3d a, Vec3d b) noexcept {
    return Vec3d{
        a.y * b.z - a.z * b.y,
        a.z * b.x - a.x * b.z,
        a.x * b.y - a.y * b.x,
    };
}

inline Vec3d normalize3d(Vec3d v, Vec3d fallback) noexcept {
    const double lenSq = dot3d(v, v);
    if (!std::isfinite(lenSq) || !(lenSq > 1e-24)) {
        return fallback;
    }
    const double len = std::sqrt(lenSq);
    if (!std::isfinite(len) || !(len > 1e-12)) {
        return fallback;
    }
    return Vec3d{v.x / len, v.y / len, v.z / len};
}

inline bool isValidPassFilter(ModelPassFilter filter) noexcept {
    return filter == ModelPassFilter::All ||
           filter == ModelPassFilter::OpaqueOnly ||
           filter == ModelPassFilter::AlphaTestOnly ||
           filter == ModelPassFilter::OpaqueAndAlphaTest ||
           filter == ModelPassFilter::AlphaBlendOnly;
}

inline bool matchesPassFilter(ModelRenderPass pass, ModelPassFilter filter) noexcept {
    switch (filter) {
        case ModelPassFilter::All:
            return true;
        case ModelPassFilter::OpaqueOnly:
            return pass == ModelRenderPass::Opaque;
        case ModelPassFilter::AlphaTestOnly:
            return pass == ModelRenderPass::AlphaTest;
        case ModelPassFilter::OpaqueAndAlphaTest:
            return pass == ModelRenderPass::Opaque || pass == ModelRenderPass::AlphaTest;
        case ModelPassFilter::AlphaBlendOnly:
            return pass == ModelRenderPass::AlphaBlend;
    }
    return false;
}

inline std::optional<unsigned> findPlayableClipIndex(const Model& model,
                                                     std::string_view candidateName) noexcept {
    const std::string_view trimmed = trimAsciiSpaces(candidateName);
    if (trimmed.empty()) {
        return std::nullopt;
    }
    // Prefer exact case match first, then ASCII case-insensitive match.
    for (std::size_t i = 0u; i < model.clips.size(); ++i) {
        const Clip& c = model.clips[i];
        if (c.keys.empty() || c.duration.empty()) {
            continue;
        }
        if (c.name == trimmed) {
            return static_cast<unsigned>(i);
        }
    }
    for (std::size_t i = 0u; i < model.clips.size(); ++i) {
        const Clip& c = model.clips[i];
        if (c.keys.empty() || c.duration.empty()) {
            continue;
        }
        if (equalsIgnoreCaseAscii(c.name, trimmed)) {
            return static_cast<unsigned>(i);
        }
    }
    return std::nullopt;
}

// Verified 1.0.0.1 Renderer::RenderObject (0050182C..00501857):
// per-frame group visibility requires groupFlags0 bit 0x02 AND frameA.groupBytes[g] != 0.
inline bool isModelGroupVisibleAtFrame(const Model& model,
                                       unsigned frameA,
                                       std::uint32_t groupIndex) noexcept {
    const std::size_t g = static_cast<std::size_t>(groupIndex);
    if (g < model.groupFlags0.size() && (model.groupFlags0[g] & 0x02u) == 0u) {
        return false;
    }
    if (frameA < model.frameInfo.size()) {
        const auto& gb = model.frameInfo[frameA].groupBytes;
        if (g < gb.size() && gb[g] == 0u) {
            return false;
        }
    }
    return true;
}

inline bool samePlaybackPose(const PlaybackSample& a, const PlaybackSample& b) noexcept {
    return a.animated == b.animated &&
           a.hasNextFrame == b.hasNextFrame &&
           a.frameA == b.frameA &&
           a.frameB == b.frameB &&
           floatBits(a.mix) == floatBits(b.mix);
}

inline void expandBounds(Bounds& bounds, bool& hasBounds, Point p) noexcept {
    if (!hasBounds) {
        bounds.min = p;
        bounds.max = p;
        hasBounds = true;
        return;
    }
    bounds.min.x = minVal(bounds.min.x, p.x);
    bounds.min.y = minVal(bounds.min.y, p.y);
    bounds.min.z = minVal(bounds.min.z, p.z);
    bounds.max.x = maxVal(bounds.max.x, p.x);
    bounds.max.y = maxVal(bounds.max.y, p.y);
    bounds.max.z = maxVal(bounds.max.z, p.z);
}

} // namespace actor_playback
} // namespace detail

// Resolves a live dinosaur actor's animation clip against decoded Model::clips:
// prefers Dinosaurs.sss Animstand ("stand" for ground dinos, "fly" for Quetzalcoatlus),
// falling back to {"fly", "glide", "stand"} for flyers or {"stand"} for ground actors.
inline ActorClipSelection selectLiveActorClip(const Model& model,
                                              std::string_view preferredClipName,
                                              bool isFlyer) {
    namespace ap = detail::actor_playback;
    ActorClipSelection out{};
    const std::string_view trimmedPreferred = ap::trimAsciiSpaces(preferredClipName);
    out.requestedName = ap::isUsableClipName(trimmedPreferred)
                            ? std::string(trimmedPreferred)
                            : std::string(isFlyer ? "fly" : "stand");

    std::array<std::string_view, 4> candidates{};
    std::size_t candidateCount = 0u;
    auto pushCandidate = [&](std::string_view name) {
        if (!ap::isUsableClipName(name) || candidateCount >= candidates.size()) {
            return;
        }
        const std::string_view trimmed = ap::trimAsciiSpaces(name);
        for (std::size_t i = 0u; i < candidateCount; ++i) {
            if (ap::equalsIgnoreCaseAscii(candidates[i], trimmed)) {
                return;
            }
        }
        candidates[candidateCount++] = trimmed;
    };

    pushCandidate(trimmedPreferred);
    if (isFlyer) {
        pushCandidate("fly");
        pushCandidate("glide");
        pushCandidate("stand");
    } else {
        pushCandidate("stand");
    }

    for (std::size_t i = 0u; i < candidateCount; ++i) {
        if (const auto idx = ap::findPlayableClipIndex(model, candidates[i]); idx.has_value()) {
            out.clipIndex = *idx;
            out.resolvedName = model.clips[*idx].name;
            out.totalDuration = clipPositiveDuration(model.clips[*idx]);
            return out;
        }
    }

    out.clipIndex = std::nullopt;
    out.resolvedName = "static_frame0";
    out.totalDuration = 0.0;
    return out;
}

struct AnimatedActorBatch {
    PlacedModelBatch pmb{};
    Matrix initialWorld{};
    Point initialWorldOrigin{};
    FogParams initialFog{};
    bool acceptsFrameFog = false;
    bool visibleAtSampleFrame = true;
    Bounds worldBounds{};
    bool hasWorldBounds = false;
    std::size_t normalAccumSize = 0u;
};

struct AnimatedActorState {
    AnimatedActorSpec spec{};
    ActorClipSelection clip{};
    double clipTimeSeconds = 0.0;
    double playbackSpeedScale = 1.0; // Multiplier applied to dt in advance(); 1.0 = normal speed
    PlaybackSample lastSample{};
    bool poseInitialized = false;
    bool hidden = false;
    std::vector<AnimatedActorBatch> batches;

    std::size_t visibleBatchCount() const noexcept {
        std::size_t count = 0u;
        for (const AnimatedActorBatch& b : batches) {
            if (b.visibleAtSampleFrame) {
                ++count;
            }
        }
        return count;
    }
};

// Shared M3 live-actor playback scene used identically by both --fly and offscreen
// --animation-time captures:
//   - Extracts animated actor batches from an assembled PlacedModelScene once at startup
//     (preserving exact skins, DrawStates, Normal-anchor + Euler world matrices, and GPU
//     texture IDs owned by placed_models.hpp).
//   - Parses each unique animated SSM model once into memory at build() time (zero per-frame
//     disk I/O).
//   - Samples clips via core/playback.hpp (advanceClipTime + sampleClip), interpolates local
//     SSM vertex positions, enforces frameA groupBytes visibility, updates tight world AABBs
//     and CPU directional+hemisphere shading in reused scratch buffers (zero per-frame heap
//     allocations), and supports frustum-culled pass submission with mandatory boundary fog.
class ActorPlaybackScene {
public:
    static ActorPlaybackScene build(PlacedModelScene& scene,
                                    const SsmModelCorpus& modelCorpus,
                                    const std::vector<AnimatedActorSpec>& actorSpecs,
                                    const ActorLightingParams& lighting) {
        ActorPlaybackScene out{};
        out.lighting_ = lighting;
        out.sunDir_ = detail::actor_playback::normalize3d(
            detail::actor_playback::Vec3d{
                static_cast<double>(lighting.toLightDirection.x),
                static_cast<double>(lighting.toLightDirection.y),
                static_cast<double>(lighting.toLightDirection.z),
            },
            detail::actor_playback::Vec3d{0.0, 1.0, 0.0});
        out.diffuseWeight_ = detail::actor_playback::clamp01(lighting.diffuseWeight);

        if (actorSpecs.empty() || scene.batches.empty()) {
            return out;
        }

        std::unordered_map<std::size_t, std::size_t> placementToSlot;
        placementToSlot.reserve(actorSpecs.size());
        std::vector<AnimatedActorState> draftActors;
        draftActors.reserve(actorSpecs.size());
        for (const AnimatedActorSpec& spec : actorSpecs) {
            if (placementToSlot.find(spec.placementIndex) != placementToSlot.end()) {
                continue;
            }
            const std::size_t slot = draftActors.size();
            placementToSlot.emplace(spec.placementIndex, slot);
            AnimatedActorState state{};
            state.spec = spec;
            draftActors.push_back(std::move(state));
        }

        // Partition scene.batches in-place: move animated actor batches out while keeping
        // static props and vegetation in exact original order.
        std::size_t staticWrite = 0u;
        for (std::size_t i = 0u; i < scene.batches.size(); ++i) {
            PlacedModelBatch& pmb = scene.batches[i];
            const auto slotIt = placementToSlot.find(pmb.placementIndex);
            if (slotIt == placementToSlot.end()) {
                if (staticWrite != i) {
                    scene.batches[staticWrite] = std::move(pmb);
                }
                ++staticWrite;
                continue;
            }

            AnimatedActorBatch ab{};
            ab.initialWorld = pmb.batch.world;
            ab.initialWorldOrigin = pmb.worldOrigin;
            ab.initialFog = pmb.batch.fog;
            ab.acceptsFrameFog = pmb.materialFogEnabled || pmb.batch.fog.enabled;
            const std::size_t vCount = pmb.batch.vertices.size();
            if (pmb.batch.sourceVertexIndices.size() == vCount && vCount > 0u) {
                std::uint32_t maxSrc = 0u;
                for (std::uint32_t id : pmb.batch.sourceVertexIndices) {
                    if (id > maxSrc) {
                        maxSrc = id;
                    }
                }
                ab.normalAccumSize = static_cast<std::size_t>(maxSrc) + 1u;
            } else {
                ab.normalAccumSize = vCount;
            }
            ab.pmb = std::move(pmb);
            draftActors[slotIt->second].batches.push_back(std::move(ab));
        }
        scene.batches.resize(staticWrite);

        std::size_t maxBatchVerts = 0u;
        std::size_t maxNormalAccum = 0u;
        std::size_t opaqueCount = 0u;
        std::size_t alphaTestCount = 0u;
        std::size_t alphaBlendCount = 0u;

        out.actors_.reserve(draftActors.size());
        for (AnimatedActorState& draft : draftActors) {
            if (draft.batches.empty()) {
                continue;
            }
            const std::uint32_t modelId =
                (draft.spec.modelAssetId != 0u)
                    ? draft.spec.modelAssetId
                    : draft.batches.front().pmb.modelAssetId;
            draft.spec.modelAssetId = modelId;

            auto modelIt = out.modelCache_.find(modelId);
            if (modelIt == out.modelCache_.end()) {
                const auto entryIt = modelCorpus.idToEntry.find(modelId);
                require(entryIt != modelCorpus.idToEntry.end(),
                        "animated actor SSM model ID missing from model corpus");
                const SsmCorpusEntry& ssmEntry = modelCorpus.entries[entryIt->second];
                Reader reader(ssmEntry.filePath);
                Model parsed(reader);
                require(!parsed.frames.empty() && !parsed.frames[0].empty(),
                        "animated actor SSM model has no frame 0 vertices");
                ++out.diskReadsAtBuild_;
                modelIt = out.modelCache_.emplace(modelId, std::move(parsed)).first;
            }
            if (draft.spec.ssmFilename.empty()) {
                const auto entryIt = modelCorpus.idToEntry.find(modelId);
                if (entryIt != modelCorpus.idToEntry.end()) {
                    draft.spec.ssmFilename = modelCorpus.entries[entryIt->second].filename;
                }
            }

            const Model& cachedModel = modelIt->second;
            draft.clip = selectLiveActorClip(
                cachedModel, draft.spec.preferredClipName, draft.spec.isFlyer);
            if (draft.clip.clipIndex.has_value()) {
                ++out.animatedActorCount_;
            } else {
                ++out.staticFallbackActorCount_;
            }

            for (const AnimatedActorBatch& ab : draft.batches) {
                ++out.totalBatchCount_;
                if (ab.pmb.batch.vertices.size() > maxBatchVerts) {
                    maxBatchVerts = ab.pmb.batch.vertices.size();
                }
                if (ab.normalAccumSize > maxNormalAccum) {
                    maxNormalAccum = ab.normalAccumSize;
                }
                if (ab.pmb.pass == ModelRenderPass::Opaque) {
                    ++opaqueCount;
                } else if (ab.pmb.pass == ModelRenderPass::AlphaTest) {
                    ++alphaTestCount;
                } else {
                    ++alphaBlendCount;
                }
            }

            out.actors_.push_back(std::move(draft));
        }

        out.hasOpaqueOrAlphaTest_ = (opaqueCount + alphaTestCount) > 0u;
        out.hasAlphaBlend_ = alphaBlendCount > 0u;
        out.worldPosScratch_.reserve(maxBatchVerts);
        out.normalAccumScratch_.reserve(maxNormalAccum);
        out.visibleOpaqueIndices_.reserve(opaqueCount);
        out.visibleAlphaTestIndices_.reserve(alphaTestCount);
        out.visibleAlphaBlendIndices_.reserve(alphaBlendCount);
        out.alphaSortScratch_.reserve(alphaBlendCount);
        return out;
    }

    // Evaluates all actors deterministically at an absolute animation timestamp (seconds).
    // Performs zero disk I/O and zero heap allocations after build().
    void evaluateAtTime(double seconds) {
        const double safeSeconds = (std::isfinite(seconds) && seconds >= 0.0) ? seconds : 0.0;
        elapsedSeconds_ = (safeSeconds == 0.0) ? 0.0 : safeSeconds;

        for (AnimatedActorState& actor : actors_) {
            const auto modelIt = modelCache_.find(actor.spec.modelAssetId);
            if (modelIt == modelCache_.end()) {
                continue;
            }
            const Model& model = modelIt->second;
            if (actor.clip.clipIndex.has_value()) {
                actor.clipTimeSeconds = advanceClipTime(
                    elapsedSeconds_,
                    0.0,
                    model,
                    *actor.clip.clipIndex,
                    actor.spec.playbackOptions.wrap);
                const PlaybackSample sample = sampleClip(
                    model,
                    *actor.clip.clipIndex,
                    actor.clipTimeSeconds,
                    actor.spec.playbackOptions);
                applySampleToActor(actor, model, sample);
            } else {
                actor.clipTimeSeconds = 0.0;
                const PlaybackSample sample = sampleClip(
                    model,
                    static_cast<unsigned>(model.clips.size()),
                    0.0,
                    actor.spec.playbackOptions);
                applySampleToActor(actor, model, sample);
            }
        }
    }

    // Advances all live actors forward by deltaSeconds using core/playback.hpp advanceClipTime
    // and sampleClip. Performs zero disk I/O and zero heap allocations after build().
    void advance(double deltaSeconds) {
        const double dt = (std::isfinite(deltaSeconds) && deltaSeconds > 0.0) ? deltaSeconds : 0.0;
        elapsedSeconds_ += dt;

        for (AnimatedActorState& actor : actors_) {
            const auto modelIt = modelCache_.find(actor.spec.modelAssetId);
            if (modelIt == modelCache_.end()) {
                continue;
            }
            const Model& model = modelIt->second;
            if (actor.clip.clipIndex.has_value()) {
                const double actorScale =
                    (std::isfinite(actor.playbackSpeedScale) && actor.playbackSpeedScale > 0.0)
                        ? actor.playbackSpeedScale
                        : 0.0;
                actor.clipTimeSeconds = advanceClipTime(
                    actor.clipTimeSeconds,
                    dt * actorScale,
                    model,
                    *actor.clip.clipIndex,
                    actor.spec.playbackOptions.wrap);
                const PlaybackSample sample = sampleClip(
                    model,
                    *actor.clip.clipIndex,
                    actor.clipTimeSeconds,
                    actor.spec.playbackOptions);
                applySampleToActor(actor, model, sample);
            } else if (!actor.poseInitialized) {
                actor.clipTimeSeconds = 0.0;
                const PlaybackSample sample = sampleClip(
                    model,
                    static_cast<unsigned>(model.clips.size()),
                    0.0,
                    actor.spec.playbackOptions);
                applySampleToActor(actor, model, sample);
            }
        }
    }

    // Updates per-frame viewProjection, boundary fog parameters, conservative frustum culling,
    // and back-to-front AlphaBlend ordering across all animated actors.
    void updateFrame(const Matrix& viewProjection,
                     Point cameraEye,
                     const FogParams* frameFog = nullptr) {
        validateMatrix(viewProjection, "non-finite viewProjection for actor playback update");
        require(std::isfinite(cameraEye.x) &&
                    std::isfinite(cameraEye.y) &&
                    std::isfinite(cameraEye.z),
                "non-finite cameraEye for actor playback update");
        if (frameFog != nullptr) {
            validateFog(*frameFog);
        }

        visibleOpaqueIndices_.clear();
        visibleAlphaTestIndices_.clear();
        visibleAlphaBlendIndices_.clear();
        alphaSortScratch_.clear();

        if (actors_.empty()) {
            return;
        }

        const FrustumPlanes frustum = extractD3DFrustumPlanes(viewProjection);

        auto alphaOrderBefore = [](const AlphaSortEntry& a, const AlphaSortEntry& b) noexcept -> bool {
            const bool aFin = std::isfinite(a.distSq);
            const bool bFin = std::isfinite(b.distSq);
            if (aFin != bFin) {
                return aFin;
            }
            return aFin && (a.distSq > b.distSq);
        };
        bool alphaAlreadySorted = true;

        for (std::size_t ai = 0u; ai < actors_.size(); ++ai) {
            AnimatedActorState& actor = actors_[ai];
            if (actor.hidden) continue;
            for (std::size_t bi = 0u; bi < actor.batches.size(); ++bi) {
                AnimatedActorBatch& ab = actor.batches[bi];
                if (!ab.visibleAtSampleFrame) {
                    continue;
                }
                if (ab.hasWorldBounds &&
                    classifyBoundsAgainstFrustum(frustum, ab.worldBounds) ==
                        FrustumRelation::Outside) {
                    continue;
                }
                ab.pmb.batch.viewProjection = viewProjection;
                ab.pmb.batch.fog =
                    (frameFog != nullptr && ab.acceptsFrameFog) ? *frameFog : ab.initialFog;

                const BatchRef ref{static_cast<std::uint32_t>(ai), static_cast<std::uint32_t>(bi)};
                if (ab.pmb.pass == ModelRenderPass::Opaque) {
                    visibleOpaqueIndices_.push_back(ref);
                } else if (ab.pmb.pass == ModelRenderPass::AlphaTest) {
                    visibleAlphaTestIndices_.push_back(ref);
                } else {
                    const double dx =
                        static_cast<double>(ab.pmb.worldOrigin.x) - static_cast<double>(cameraEye.x);
                    const double dy =
                        static_cast<double>(ab.pmb.worldOrigin.y) - static_cast<double>(cameraEye.y);
                    const double dz =
                        static_cast<double>(ab.pmb.worldOrigin.z) - static_cast<double>(cameraEye.z);
                    const double distSq = dx * dx + dy * dy + dz * dz;
                    const AlphaSortEntry nextEntry{distSq, ref};
                    if (!alphaSortScratch_.empty() &&
                        alphaOrderBefore(nextEntry, alphaSortScratch_.back())) {
                        alphaAlreadySorted = false;
                    }
                    alphaSortScratch_.push_back(nextEntry);
                }
            }
        }

        if (!alphaAlreadySorted && alphaSortScratch_.size() > 1u) {
            std::stable_sort(
                alphaSortScratch_.begin(), alphaSortScratch_.end(), alphaOrderBefore);
        }
        for (const AlphaSortEntry& entry : alphaSortScratch_) {
            visibleAlphaBlendIndices_.push_back(entry.ref);
        }
    }

    template <class Fn>
    void forEachVisibleBatchWhile(ModelPassFilter filter, Fn&& fn) const {
        if (!detail::actor_playback::isValidPassFilter(filter)) {
            return;
        }
        if (detail::actor_playback::matchesPassFilter(ModelRenderPass::Opaque, filter)) {
            for (const BatchRef& ref : visibleOpaqueIndices_) {
                if (!fn(actors_[ref.actorIndex].batches[ref.batchIndex].pmb)) {
                    return;
                }
            }
        }
        if (detail::actor_playback::matchesPassFilter(ModelRenderPass::AlphaTest, filter)) {
            for (const BatchRef& ref : visibleAlphaTestIndices_) {
                if (!fn(actors_[ref.actorIndex].batches[ref.batchIndex].pmb)) {
                    return;
                }
            }
        }
        if (detail::actor_playback::matchesPassFilter(ModelRenderPass::AlphaBlend, filter)) {
            for (const BatchRef& ref : visibleAlphaBlendIndices_) {
                if (!fn(actors_[ref.actorIndex].batches[ref.batchIndex].pmb)) {
                    return;
                }
            }
        }
    }

    // Visits every currently active (frameA groupBytes-visible) animated actor batch across
    // all actors, independent of frustum culling (used by offscreen visibility diagnostics).
    template <class Fn>
    void forEachActiveBatch(Fn&& fn) const {
        for (const AnimatedActorState& actor : actors_) {
            if (actor.hidden) continue;
            for (const AnimatedActorBatch& ab : actor.batches) {
                if (ab.visibleAtSampleFrame) {
                    fn(ab.pmb);
                }
            }
        }
    }

    bool empty() const noexcept { return actors_.empty(); }
    bool hasOpaqueOrAlphaTest() const noexcept { return hasOpaqueOrAlphaTest_; }
    bool hasAlphaBlend() const noexcept { return hasAlphaBlend_; }
    std::size_t actorCount() const noexcept { return actors_.size(); }
    std::size_t animatedActorCount() const noexcept { return animatedActorCount_; }
    std::size_t staticFallbackActorCount() const noexcept { return staticFallbackActorCount_; }
    std::size_t totalBatchCount() const noexcept { return totalBatchCount_; }
    std::size_t uniqueModelsCached() const noexcept { return modelCache_.size(); }
    std::size_t diskReadsAtBuild() const noexcept { return diskReadsAtBuild_; }
    std::size_t diskReadsPerFrame() const noexcept { return 0u; }
    double elapsedSeconds() const noexcept { return elapsedSeconds_; }
    // Sets the per-actor animation time multiplier applied during advance(deltaSeconds).
    // Non-finite or negative values are clamped to 0.0.
    void setActorPlaybackSpeedScale(std::size_t actorIndex, double speedScale) noexcept {
        if (actorIndex >= actors_.size()) {
            return;
        }
        const double s = (std::isfinite(speedScale) && speedScale > 0.0) ? speedScale : 0.0;
        actors_[actorIndex].playbackSpeedScale = s;
    }

    double actorPlaybackSpeedScale(std::size_t actorIndex) const noexcept {
        if (actorIndex >= actors_.size()) {
            return 1.0;
        }
        return actors_[actorIndex].playbackSpeedScale;
    }

    // Switches an actor's active animation clip by matching preferredClipName (exact then
    // ASCII case-insensitive) against its cached Model::clips. Returns true if the clip is
    // found and active (or already active), false if no matching playable clip exists.
    bool setActorClip(std::size_t actorIndex,
                      std::string_view preferredClipName,
                      bool wrap = true,
                      bool resetTimeIfChanged = true) {
        if (actorIndex >= actors_.size()) {
            return false;
        }
        AnimatedActorState& actor = actors_[actorIndex];
        const auto modelIt = modelCache_.find(actor.spec.modelAssetId);
        if (modelIt == modelCache_.end()) {
            return false;
        }
        const Model& model = modelIt->second;
        const auto idx = detail::actor_playback::findPlayableClipIndex(model, preferredClipName);
        if (!idx.has_value()) {
            return false;
        }
        actor.spec.playbackOptions.wrap = wrap ? ClipWrapMode::Loop : ClipWrapMode::Clamp;
        if (actor.clip.clipIndex.has_value() && *actor.clip.clipIndex == *idx) {
            return true;
        }
        actor.clip.clipIndex = *idx;
        actor.clip.requestedName =
            std::string(detail::actor_playback::trimAsciiSpaces(preferredClipName));
        actor.clip.resolvedName = model.clips[*idx].name;
        actor.clip.totalDuration = clipPositiveDuration(model.clips[*idx]);
        if (resetTimeIfChanged) {
            actor.clipTimeSeconds = 0.0;
        }
        actor.poseInitialized = false;
        const PlaybackSample sample = sampleClip(
            model, *idx, actor.clipTimeSeconds, actor.spec.playbackOptions);
        applySampleToActor(actor, model, sample);
        return true;
    }

    // Selects the first playable clip from candidates for actorIndex.
    // Returns the resolved clip name if a playable clip was matched, or std::nullopt otherwise.
    std::optional<std::string_view> setActorClipFromCandidates(
        std::size_t actorIndex,
        std::initializer_list<std::string_view> candidates,
        bool wrap = true,
        bool resetTimeIfChanged = true) {
        if (actorIndex >= actors_.size()) {
            return std::nullopt;
        }
        for (std::string_view name : candidates) {
            if (!detail::actor_playback::isUsableClipName(name)) {
                continue;
            }
            if (setActorClip(actorIndex, name, wrap, resetTimeIfChanged)) {
                return std::string_view(actors_[actorIndex].clip.resolvedName);
            }
        }
        return std::nullopt;
    }

    // Updates every batch of an animated actor to match a live gameplay world transform
    // and recomputes transformed world bounds so moving/turning actors are culled against
    // their live world AABB rather than their original spawn bounds.
    void applyActorBatchTransform(std::size_t actorIndex,
                                  const Matrix& world,
                                  Point worldOrigin) noexcept {
        if (actorIndex >= actors_.size()) {
            return;
        }
        AnimatedActorState& actor = actors_[actorIndex];
        for (AnimatedActorBatch& ab : actor.batches) {
            ab.pmb.batch.world = world;
            ab.pmb.worldOrigin = worldOrigin;
            Bounds worldBounds{};
            bool hasBounds = false;
            bool allWorldFinite = !ab.pmb.batch.vertices.empty();
            for (const auto& v : ab.pmb.batch.vertices) {
                const Point wp = transformPoint(v.position, world);
                if (std::isfinite(wp.x) && std::isfinite(wp.y) && std::isfinite(wp.z)) {
                    detail::actor_playback::expandBounds(worldBounds, hasBounds, wp);
                } else {
                    allWorldFinite = false;
                    break;
                }
            }
            ab.hasWorldBounds = allWorldFinite && hasBounds;
            if (ab.hasWorldBounds) {
                ab.worldBounds = worldBounds;
            }
        }
    }

    // Shifts every batch of an animated actor vertically in world space so a
    // death/sleep pose whose keyframes dip below the terrain surface rests on targetMinY.
    void applyActorGroundLiftY(std::size_t actorIndex, float targetMinY) noexcept {
        if (actorIndex >= actors_.size() || !std::isfinite(targetMinY)) {
            return;
        }
        AnimatedActorState& actor = actors_[actorIndex];
        float minY = 0.0f;
        bool hasMinY = false;
        for (const AnimatedActorBatch& ab : actor.batches) {
            if (!ab.hasWorldBounds || !ab.visibleAtSampleFrame) {
                continue;
            }
            if (!hasMinY || ab.worldBounds.min.y < minY) {
                minY = ab.worldBounds.min.y;
                hasMinY = true;
            }
        }
        if (!hasMinY || !std::isfinite(minY) || minY >= targetMinY) {
            return;
        }
        // Clamp lift so steep hillside death poses don't levitate the entire carcass meters into the air.
        const float liftY = std::clamp(targetMinY - minY, 0.0f, 0.28f);
        for (AnimatedActorBatch& ab : actor.batches) {
            ab.pmb.batch.world[3][1] += liftY;
            ab.pmb.worldOrigin.y += liftY;
            if (ab.hasWorldBounds) {
                ab.worldBounds.min.y += liftY;
                ab.worldBounds.max.y += liftY;
            }
        }
    }

    // Returns the initial world matrix recorded at build() time for actorIndex's first batch.
    const Matrix* actorInitialWorld(std::size_t actorIndex) const noexcept {
        if (actorIndex >= actors_.size() || actors_[actorIndex].batches.empty()) {
            return nullptr;
        }
        return &actors_[actorIndex].batches.front().initialWorld;
    }

    void setActorHidden(std::size_t index, bool hidden) noexcept {
        if (index < actors_.size()) actors_[index].hidden = hidden;
    }

    const std::vector<AnimatedActorState>& actors() const noexcept { return actors_; }

private:
    struct BatchRef {
        std::uint32_t actorIndex = 0u;
        std::uint32_t batchIndex = 0u;
    };

    struct AlphaSortEntry {
        double distSq = 0.0;
        BatchRef ref{};
    };

    void applySampleToActor(AnimatedActorState& actor,
                            const Model& model,
                            const PlaybackSample& sample) {
        namespace ap = detail::actor_playback;
        if (actor.poseInitialized && ap::samePlaybackPose(actor.lastSample, sample)) {
            actor.lastSample = sample;
            return;
        }
        if (sample.frameA >= model.frames.size() || model.frames[sample.frameA].empty()) {
            return;
        }

        const auto& vertsA = model.frames[sample.frameA];
        const bool interp =
            sample.hasNextFrame &&
            sample.mix != 0.0f &&
            sample.frameA != sample.frameB &&
            sample.frameB < model.frames.size() &&
            model.frames[sample.frameB].size() == vertsA.size();
        const auto& vertsB = interp ? model.frames[sample.frameB] : vertsA;
        const float mix = interp ? sample.mix : 0.0f;

        for (AnimatedActorBatch& ab : actor.batches) {
            DrawBatch& batch = ab.pmb.batch;
            const bool visible = ap::isModelGroupVisibleAtFrame(
                model, sample.frameA, batch.materialGroup);
            ab.visibleAtSampleFrame = visible;
            if (!visible) {
                ab.hasWorldBounds = false;
                continue;
            }

            const std::size_t vCount = batch.vertices.size();
            const std::size_t triCount = batch.indices.size() / 3u;
            const bool hasSrcIds = (batch.sourceVertexIndices.size() == vCount);

            if (hasSrcIds) {
                for (std::size_t i = 0u; i < vCount; ++i) {
                    const std::uint32_t srcIdx = batch.sourceVertexIndices[i];
                    if (srcIdx >= vertsA.size()) {
                        continue;
                    }
                    const Point pA = vertsA[srcIdx];
                    Point posed = pA;
                    if (interp) {
                        const Point pB = vertsB[srcIdx];
                        const Point blended{
                            pA.x + (pB.x - pA.x) * mix,
                            pA.y + (pB.y - pA.y) * mix,
                            pA.z + (pB.z - pA.z) * mix,
                        };
                        if (std::isfinite(blended.x) &&
                            std::isfinite(blended.y) &&
                            std::isfinite(blended.z)) {
                            posed = blended;
                        }
                    }
                    batch.vertices[i].position = posed;
                }
            }

            worldPosScratch_.resize(vCount);
            Bounds worldBounds{};
            bool hasBounds = false;
            bool allWorldFinite = (vCount > 0u);
            for (std::size_t i = 0u; i < vCount; ++i) {
                const Point wp = transformPoint(batch.vertices[i].position, batch.world);
                worldPosScratch_[i] = ap::Vec3d{
                    static_cast<double>(wp.x),
                    static_cast<double>(wp.y),
                    static_cast<double>(wp.z),
                };
                if (std::isfinite(wp.x) && std::isfinite(wp.y) && std::isfinite(wp.z)) {
                    ap::expandBounds(worldBounds, hasBounds, wp);
                } else {
                    allWorldFinite = false;
                }
            }
            ab.hasWorldBounds = allWorldFinite && hasBounds;
            if (ab.hasWorldBounds) {
                ab.worldBounds = worldBounds;
            }

            // Recompute CPU vertex lighting matching placed_models.hpp::shadePlacedModelScene
            // while preserving per-vertex alpha bytes unchanged.
            if (!ab.pmb.materialLit ||
                batch.state.vertexColor == VertexColorMode::Ignore ||
                vCount == 0u ||
                triCount == 0u) {
                continue;
            }

            const std::size_t accumSize =
                (ab.normalAccumSize >= vCount || hasSrcIds) ? ab.normalAccumSize : vCount;
            normalAccumScratch_.assign(accumSize, ap::Vec3d{0.0, 0.0, 0.0});

            const bool visibleIsCCW =
                batch.state.frontCounterClockwise != (batch.state.cull == CullMode::Front);
            const double windingSign = visibleIsCCW ? -1.0 : 1.0;

            for (std::size_t t = 0u; t < triCount; ++t) {
                const std::uint32_t i0 = batch.indices[t * 3u + 0u];
                const std::uint32_t i1 = batch.indices[t * 3u + 1u];
                const std::uint32_t i2 = batch.indices[t * 3u + 2u];
                if (i0 >= vCount || i1 >= vCount || i2 >= vCount) {
                    continue;
                }
                const ap::Vec3d& p0 = worldPosScratch_[i0];
                const ap::Vec3d& p1 = worldPosScratch_[i1];
                const ap::Vec3d& p2 = worldPosScratch_[i2];
                const ap::Vec3d e1{p1.x - p0.x, p1.y - p0.y, p1.z - p0.z};
                const ap::Vec3d e2{p2.x - p0.x, p2.y - p0.y, p2.z - p0.z};
                const ap::Vec3d fn = ap::cross3d(e1, e2);
                const std::array<std::uint32_t, 3> triVerts{i0, i1, i2};
                for (std::uint32_t vi : triVerts) {
                    const std::size_t slot =
                        hasSrcIds ? static_cast<std::size_t>(batch.sourceVertexIndices[vi]) : vi;
                    if (slot < normalAccumScratch_.size()) {
                        normalAccumScratch_[slot].x += fn.x * windingSign;
                        normalAccumScratch_[slot].y += fn.y * windingSign;
                        normalAccumScratch_[slot].z += fn.z * windingSign;
                    }
                }
            }

            const bool twoSided = (batch.state.cull == CullMode::None);
            for (std::size_t i = 0u; i < vCount; ++i) {
                const std::size_t slot =
                    hasSrcIds ? static_cast<std::size_t>(batch.sourceVertexIndices[i]) : i;
                const ap::Vec3d accumN =
                    (slot < normalAccumScratch_.size()) ? normalAccumScratch_[slot]
                                                        : ap::Vec3d{0.0, 1.0, 0.0};
                const ap::Vec3d n = ap::normalize3d(accumN, ap::Vec3d{0.0, 1.0, 0.0});
                const double rawDot = ap::dot3d(n, sunDir_);
                const float ndotl = ap::clamp01(
                    static_cast<float>(twoSided ? std::abs(rawDot) : rawDot));
                const float upLift =
                    0.85f +
                    0.15f * ap::clamp01(
                                static_cast<float>(twoSided ? std::abs(n.y) : (0.5 * (n.y + 1.0))));
                const float r = ap::clamp01(
                    lighting_.ambientRgb[0] * upLift +
                    diffuseWeight_ * ndotl * lighting_.diffuseRgb[0]);
                const float g = ap::clamp01(
                    lighting_.ambientRgb[1] * upLift +
                    diffuseWeight_ * ndotl * lighting_.diffuseRgb[1]);
                const float b = ap::clamp01(
                    lighting_.ambientRgb[2] * upLift +
                    diffuseWeight_ * ndotl * lighting_.diffuseRgb[2]);
                batch.vertices[i].color = {
                    ap::floatToByte(r),
                    ap::floatToByte(g),
                    ap::floatToByte(b),
                };
            }
        }

        actor.lastSample = sample;
        actor.poseInitialized = true;
    }

    ActorLightingParams lighting_{};
    detail::actor_playback::Vec3d sunDir_{0.0, 1.0, 0.0};
    float diffuseWeight_ = 0.42f;
    double elapsedSeconds_ = 0.0;
    std::size_t diskReadsAtBuild_ = 0u;
    std::size_t animatedActorCount_ = 0u;
    std::size_t staticFallbackActorCount_ = 0u;
    std::size_t totalBatchCount_ = 0u;
    bool hasOpaqueOrAlphaTest_ = false;
    bool hasAlphaBlend_ = false;

    std::unordered_map<std::uint32_t, Model> modelCache_;
    std::vector<AnimatedActorState> actors_;

    std::vector<detail::actor_playback::Vec3d> worldPosScratch_;
    std::vector<detail::actor_playback::Vec3d> normalAccumScratch_;
    std::vector<BatchRef> visibleOpaqueIndices_;
    std::vector<BatchRef> visibleAlphaTestIndices_;
    std::vector<BatchRef> visibleAlphaBlendIndices_;
    std::vector<AlphaSortEntry> alphaSortScratch_;
};

// Logs the actor playback summary and per-actor sampled frame state (clip, frameA/frameB, mix).
inline void logActorPlaybackSamples(std::ostream& os,
                                    const ActorPlaybackScene& actors,
                                    const char* modeLabel,
                                    double requestedTimeSeconds) {
    const std::ios::fmtflags savedFlags = os.flags();
    const std::streamsize savedPrec = os.precision();
    os << std::fixed << std::setprecision(4);

    os << "actor_playback"
       << " mode=" << (modeLabel ? modeLabel : "unknown")
       << " animation_time=" << requestedTimeSeconds
       << " actors=" << actors.actorCount()
       << " animated_actors=" << actors.animatedActorCount()
       << " static_fallback=" << actors.staticFallbackActorCount()
       << " unique_models_cached=" << actors.uniqueModelsCached()
       << " build_disk_reads=" << actors.diskReadsAtBuild()
       << " disk_reads_per_frame=" << actors.diskReadsPerFrame()
       << "\n";

    const auto& list = actors.actors();
    for (std::size_t i = 0u; i < list.size(); ++i) {
        const AnimatedActorState& actor = list[i];
        const PlaybackSample& s = actor.lastSample;
        const bool interp = s.hasNextFrame && s.mix != 0.0f && s.frameA != s.frameB;
        os << "actor_playback_actor[" << i << "]"
           << " actor=\"" << actor.spec.actorName << "\""
           << " species=" << actor.spec.speciesName
           << " ssm=\"" << actor.spec.ssmFilename << "\""
           << " clip=\"" << actor.clip.resolvedName << "\""
           << " clip_index=";
        if (actor.clip.clipIndex.has_value()) {
            os << *actor.clip.clipIndex;
        } else {
            os << "none";
        }
        os << " time=" << requestedTimeSeconds
           << " clip_time=" << actor.clipTimeSeconds
           << " duration=" << s.totalDuration
           << " key=" << s.keyIndex << "->" << s.nextKeyIndex
           << " frameA=" << s.frameA
           << " frameB=" << s.frameB
           << " mix=" << s.mix
           << " interp=" << (interp ? 1 : 0)
           << " animated=" << (s.animated ? 1 : 0)
           << " visible_batches=" << actor.visibleBatchCount()
           << "/" << actor.batches.size()
           << "\n";
    }

    os.flags(savedFlags);
    os.precision(savedPrec);
}

#if defined(PP_PLACED_MODELS_HAS_D3D11)
namespace d3d11 {

// Submits frustum-visible animated actor batches matching filter through D3D11Renderer or
// ProductionD3D11Submitter using the caller's already-uploaded PlacedModelGpuCache.
namespace actor_mark_detail {
template <class T, class = void>
struct SubmitterActorMark {
    static bool set(T&, bool) noexcept { return false; }
};
template <class T>
struct SubmitterActorMark<T, std::void_t<decltype(std::declval<T&>().setActorBatchSubmission(true))>> {
    static bool set(T& s, bool v) noexcept { s.setActorBatchSubmission(v); return true; }
};
} // namespace actor_mark_detail

template <class SubmitterT>
inline HRESULT submitAnimatedActorPass(SubmitterT& submitter,
                                       const OffscreenPassTarget& target,
                                       const ActorPlaybackScene& actors,
                                       const PlacedModelGpuCache& gpuCache,
                                       ModelPassFilter filter = ModelPassFilter::All,
                                       PlacedModelSubmitStats* outStats = nullptr,
                                       bool allowSkipMissingSrv = true,
                                       bool thermalActorMark = true) noexcept {
    if (outStats) {
        *outStats = PlacedModelSubmitStats{};
    }
    if (!detail::actor_playback::isValidPassFilter(filter)) {
        return E_INVALIDARG;
    }

    HRESULT resultHr = S_OK;
    const bool markActors = thermalActorMark;
    if (markActors) {
        if (actor_mark_detail::SubmitterActorMark<SubmitterT>::set(submitter, true)) {
            submitter.setActorBatchSubmission(true);
        }
    }
    actors.forEachVisibleBatchWhile(filter, [&](const PlacedModelBatch& pmb) noexcept -> bool {
        if (!pmb.batch.texture.bound) {
            if (allowSkipMissingSrv) {
                if (outStats) ++outStats->batchesSkippedUnbound;
                return true;
            }
            resultHr = E_INVALIDARG;
            return false;
        }
        ID3D11ShaderResourceView* srv = gpuCache.findSrv(pmb.batch.texture.id);
        if (!srv) {
            if (allowSkipMissingSrv) {
                if (outStats) ++outStats->batchesSkippedMissingSrv;
                return true;
            }
            resultHr = E_INVALIDARG;
            return false;
        }
        const BlendMode blendMode =
            pmb.usesAdditiveBlend ? BlendMode::Additive : BlendMode::Standard;
        const HRESULT hr = submitter.submitBatch(target, pmb.batch, srv, blendMode);
        if (FAILED(hr)) {
            resultHr = hr;
            return false;
        }
        if (outStats) {
            ++outStats->batchesSubmitted;
            if (pmb.usesAdditiveBlend) {
                ++outStats->batchesSubmittedAdditive;
            }
            outStats->trianglesSubmitted += pmb.batch.indices.size() / 3u;
        }
        return true;
    });
    if (markActors) {
        if (actor_mark_detail::SubmitterActorMark<SubmitterT>::set(submitter, false)) {
            submitter.setActorBatchSubmission(false);
        }
    }
    return resultHr;
}

} // namespace d3d11
#endif // PP_PLACED_MODELS_HAS_D3D11

} // namespace pp
