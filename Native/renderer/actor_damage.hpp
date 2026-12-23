#pragma once

#include "core/shot_trace.hpp"
#include "core/stex.hpp"
#include "renderer/actor_playback.hpp"

namespace pp {

// SDinosaur::vtable[27] asks 0x404320 for DamageScale at the struck UV.
// Keep only tagged polygons, independent of the resolution of replacement art.
struct DamageRegion {
    float scale = 1.f;
    std::vector<std::array<float, 2>> points;

    bool contains(double u, double v) const noexcept {
        bool inside = false;
        for (std::size_t i = 0, j = points.size() - 1; i < points.size(); j = i++) {
            const auto& a = points[i];
            const auto& b = points[j];
            if ((a[1] > v) != (b[1] > v) &&
                u < a[0] + (v - a[1]) * (b[0] - a[0]) / (b[1] - a[1])) inside = !inside;
        }
        return inside;
    }
};

using ActorDamageMap = std::unordered_map<std::uint32_t, std::vector<DamageRegion>>;

inline ActorDamageMap loadActorDamageMap(const PlacedModelScene& scene,
                                          const ActorPlaybackScene& actors) {
    ActorDamageMap map;
    for (const auto& actor : actors.actors())
        for (const auto& ab : actor.batches)
            if (ab.pmb.batch.texture.bound) map.try_emplace(ab.pmb.batch.texture.id);
    for (const auto& request : scene.textureRequests) {
        auto it = map.find(request.textureId);
        if (it == map.end() || request.stxPath.empty()) continue;
        try {
            Reader reader(request.stxPath);
            StexTexture texture(reader);
            for (const auto& region : texture.regions) {
                for (const auto& tag : region.tags) {
                    if (tag.first != "DamageScale" || region.pointCount < 3) continue;
                    DamageRegion r;
                    r.scale = std::stof(tag.second);
                    if (!std::isfinite(r.scale) || r.scale < 0.f) continue;
                    r.points.resize(region.pointCount);
                    std::memcpy(r.points.data(), texture.rawBytes.data() + region.opaquePoints.offset,
                                region.opaquePoints.size);
                    it->second.push_back(std::move(r));
                }
            }
        } catch (const std::exception&) {
            // Missing or invalid optional material metadata uses the executable default.
            it->second.clear();
        }
    }
    return map;
}

inline float actorHitScale(const ActorDamageMap& map, const AnimatedActorState& actor,
                           Point origin, Point direction) noexcept {
    namespace ap = detail::actor_playback;
    const auto diff = [](Point a, Point b) -> ap::Vec3d { return {a.x-b.x, a.y-b.y, a.z-b.z}; };
    const ap::Vec3d ray{direction.x, direction.y, direction.z};
    double nearest = std::numeric_limits<double>::infinity();
    float scale = kDefaultDamageScale;
    for (const auto& ab : actor.batches) {
        if (!ab.visibleAtSampleFrame) continue;
        const auto& batch = ab.pmb.batch;
        const auto material = map.find(batch.texture.id);
        // Moller-Trumbore on the last rendered pose. An untagged surface
        // in front of a weak spot must still occlude the weak spot.
        for (std::size_t i = 2; i < batch.indices.size(); i += 3) {
            const auto& a = batch.vertices[batch.indices[i-2]];
            const auto& b = batch.vertices[batch.indices[i-1]];
            const auto& c = batch.vertices[batch.indices[i]];
            const Point p = transformPoint(a.position, batch.world);
            const auto e1 = diff(transformPoint(b.position, batch.world), p);
            const auto e2 = diff(transformPoint(c.position, batch.world), p);
            const auto h = ap::cross3d(ray, e2);
            const double det = ap::dot3d(e1, h);
            if (std::abs(det) < 1.e-10) continue;
            const auto s = diff(origin, p);
            const double x = ap::dot3d(s, h) / det;
            if (x < 0 || x > 1) continue;
            const auto q = ap::cross3d(s, e1);
            const double y = ap::dot3d(ray, q) / det;
            if (y < 0 || x + y > 1) continue;
            const double t = ap::dot3d(e2, q) / det;
            if (t < 0 || t >= nearest) continue;
            nearest = t;
            scale = kDefaultDamageScale;
            if (!batch.texture.bound || material == map.end()) continue;
            for (const auto& region : material->second) {
                if (region.contains(a.u + x*(b.u-a.u) + y*(c.u-a.u),
                                    a.v + x*(b.v-a.v) + y*(c.v-a.v))) {
                    scale = region.scale;
                    break;
                }
            }
        }
    }
    return scale;
}
} // namespace pp
