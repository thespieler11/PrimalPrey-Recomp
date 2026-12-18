#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "water_anim.hpp"
#include "weather_sky.hpp"

namespace pp::visuals {

// ---------------------------------------------------------------------------
// Deterministic Render Draw Batcher over VisualFrameState + VisualMaterialCache
// ---------------------------------------------------------------------------

enum class VisualDrawPass : std::uint8_t {
    Sky = 0,             // skybox 5 faces, clouds, celestial bodies
    WorldOpaque = 1,     // terrain & solid opaque meshes (e.g. bark, no_fog)
    WorldAlphaTest = 2,  // cutout/foliage meshes (e.g. todite, branches)
    Water = 3,           // water plane & reflections
    WorldAlphaBlend = 4, // translucent meshes & weather particles (e.g. alpha)
    Overlay = 5,         // depth-disabled HUD/overlay draws (e.g. crosshair_*, tsu)
};

inline constexpr std::size_t kVisualDrawPassCount = 6;

inline constexpr const char* visualDrawPassName(VisualDrawPass pass) noexcept {
    switch (pass) {
    case VisualDrawPass::Sky:
        return "Sky";
    case VisualDrawPass::WorldOpaque:
        return "WorldOpaque";
    case VisualDrawPass::WorldAlphaTest:
        return "WorldAlphaTest";
    case VisualDrawPass::Water:
        return "Water";
    case VisualDrawPass::WorldAlphaBlend:
        return "WorldAlphaBlend";
    case VisualDrawPass::Overlay:
        return "Overlay";
    }
    return "WorldOpaque";
}

inline constexpr std::size_t visualDrawPassIndex(VisualDrawPass pass) noexcept {
    const auto idx = static_cast<std::size_t>(pass);
    return idx < kVisualDrawPassCount ? idx : 1;
}

inline constexpr VisualDrawPass passForMaterialBucket(MaterialSortBucket bucket) noexcept {
    switch (bucket) {
    case MaterialSortBucket::Opaque:
        return VisualDrawPass::WorldOpaque;
    case MaterialSortBucket::AlphaTest:
        return VisualDrawPass::WorldAlphaTest;
    case MaterialSortBucket::AlphaBlend:
        return VisualDrawPass::WorldAlphaBlend;
    case MaterialSortBucket::Overlay:
        return VisualDrawPass::Overlay;
    }
    return VisualDrawPass::WorldOpaque;
}

inline constexpr bool isBackToFrontPass(VisualDrawPass pass) noexcept {
    return pass == VisualDrawPass::Water || pass == VisualDrawPass::WorldAlphaBlend;
}

struct DrawQueueItem {
    VisualDrawPass pass = VisualDrawPass::WorldOpaque;
    MaterialSortKey sortKey{};
    DrawState drawState{};
    std::string materialStem;
    std::uint32_t meshId = 0;
    std::uint16_t materialId = 0;
    float cameraDistance = 0.0f;
    bool fogEnabled = true;
};

struct DrawQueueRange {
    VisualDrawPass pass = VisualDrawPass::WorldOpaque;
    std::size_t offset = 0;
    std::size_t count = 0;
};

struct DrawBatchStats {
    std::size_t totalItems = 0;
    std::array<std::size_t, kVisualDrawPassCount> passCounts{};
    std::size_t passChanges = 0;
    std::size_t materialChanges = 0;
};

// Lightweight draw queue batcher that resolves material stems against
// VisualMaterialCache and sorts items deterministically into verified
// sky -> opaque -> alpha-test -> water -> alpha-blend -> overlay pass order.
struct RenderDrawBatcher {
    std::vector<DrawQueueItem> items;

    void clear() noexcept {
        items.clear();
    }

    void reserve(std::size_t count) {
        items.reserve(count);
    }

    bool empty() const noexcept {
        return items.empty();
    }

    std::size_t size() const noexcept {
        return items.size();
    }

    void submit(VisualDrawPass pass,
                const VisualMaterialCache& cache,
                std::string_view materialStem,
                std::uint32_t meshId,
                std::uint16_t materialId = 0,
                float cameraDistance = 0.0f) {
        DrawQueueItem item{};
        item.pass = pass;
        item.materialStem = VisualMaterialCache::normalizeStem(materialStem);
        item.meshId = meshId;
        item.materialId = materialId;
        item.cameraDistance = cameraDistance;
        item.sortKey = cache.computeSortKey(item.materialStem, materialId);
        item.drawState = cache.drawStateOrDefault(item.materialStem);
        item.fogEnabled = cache.isFogEnabled(item.materialStem);
        items.push_back(std::move(item));
    }

    void submitAuto(const VisualMaterialCache& cache,
                    std::string_view materialStem,
                    std::uint32_t meshId,
                    std::uint16_t materialId = 0,
                    float cameraDistance = 0.0f) {
        const VisualDrawPass pass = passForMaterialBucket(cache.sortBucket(materialStem));
        submit(pass, cache, materialStem, meshId, materialId, cameraDistance);
    }

    void sort() {
        std::sort(items.begin(), items.end(), [](const DrawQueueItem& a, const DrawQueueItem& b) {
            if (a.pass != b.pass) {
                return static_cast<std::uint8_t>(a.pass) < static_cast<std::uint8_t>(b.pass);
            }
            if (isBackToFrontPass(a.pass)) {
                if (a.cameraDistance != b.cameraDistance) {
                    return a.cameraDistance > b.cameraDistance;
                }
                if (a.sortKey.value != b.sortKey.value) {
                    return a.sortKey.value < b.sortKey.value;
                }
                return a.meshId < b.meshId;
            }
            if (a.sortKey.value != b.sortKey.value) {
                return a.sortKey.value < b.sortKey.value;
            }
            if (a.cameraDistance != b.cameraDistance) {
                return a.cameraDistance < b.cameraDistance;
            }
            return a.meshId < b.meshId;
        });
    }

    std::array<DrawQueueRange, kVisualDrawPassCount> passRanges() const noexcept {
        std::array<DrawQueueRange, kVisualDrawPassCount> ranges{};
        for (std::size_t i = 0; i < kVisualDrawPassCount; ++i) {
            ranges[i].pass = static_cast<VisualDrawPass>(i);
        }
        std::size_t i = 0;
        while (i < items.size()) {
            const VisualDrawPass pass = items[i].pass;
            const std::size_t idx = visualDrawPassIndex(pass);
            const std::size_t start = i;
            while (i < items.size() && items[i].pass == pass) {
                ++i;
            }
            if (ranges[idx].count == 0) {
                ranges[idx].offset = start;
                ranges[idx].count = i - start;
            }
        }
        return ranges;
    }

    DrawBatchStats computeStats() const noexcept {
        DrawBatchStats stats{};
        stats.totalItems = items.size();
        for (std::size_t i = 0; i < items.size(); ++i) {
            const auto& item = items[i];
            ++stats.passCounts[visualDrawPassIndex(item.pass)];
            if (i == 0) {
                stats.passChanges = 1;
                stats.materialChanges = 1;
            } else {
                const auto& prev = items[i - 1];
                if (item.pass != prev.pass) {
                    ++stats.passChanges;
                }
                if (item.sortKey.value != prev.sortKey.value ||
                    item.fogEnabled != prev.fogEnabled) {
                    ++stats.materialChanges;
                }
            }
        }
        return stats;
    }
};

struct VisualDrawSubmission {
    VisualFrameState frame{};
    std::vector<DrawQueueItem> sortedItems;
    std::array<DrawQueueRange, kVisualDrawPassCount> passRanges{};
    DrawBatchStats stats{};
};

inline VisualDrawSubmission finalizeVisualSubmission(const VisualFrameState& frame,
                                                     RenderDrawBatcher& batcher) {
    batcher.sort();
    VisualDrawSubmission out{};
    out.frame = frame;
    out.sortedItems = batcher.items;
    out.passRanges = batcher.passRanges();
    out.stats = batcher.computeStats();
    return out;
}

} // namespace pp::visuals
