#pragma once
#include <Entities/Track.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <glm/glm.hpp>
#include <unordered_map>
#include <vector>

namespace OpenNFS::Replay {
    // Everything drawn of a track, to ask whether a camera can see past it. Trees, signs and hedges are not solid, so
    // the physics lets a camera stand inside them. Holes in a texture can be seen through.
    class Scenery {
      public:
        explicit Scenery(LibOpenNFS::Track const &track) {
            for (auto const &block : track.trackBlocks) {
                for (auto const &entity : block.track) Add(track, entity, glm::vec3(0));
                for (auto const &entity : block.objects) Add(track, entity, entity.geometry.position);
            }
            for (auto const &entity : track.globalObjects) Add(track, entity, entity.geometry.position);
        }
        std::size_t Size() const { return m_triangles.size(); }

        // How much of the way from the first point to the second is free, 0 to 1.
        float Free(glm::vec3 from, glm::vec3 to) const {
            auto const way = to - from;
            int const steps = std::max(1, int(std::ceil(glm::length(glm::vec2(way.x, way.z)) / Cell)));
            float free = 1.f;
            for (int step = 0; step < steps && free > float(step) / steps; ++step) {
                auto const a = from + way * (float(step) / steps), b = from + way * (float(step + 1) / steps);
                Cells(glm::min(a, b), glm::max(a, b), [&](std::uint64_t key) {
                    if (auto const cell = m_cells.find(key); cell != m_cells.end())
                        for (auto const index : cell->second) free = std::min(free, Hit(m_triangles[index], from, way));
                });
            }
            return free;
        }

      private:
        static constexpr float Cell = 12.f;
        struct Triangle {
            glm::vec3 corner, first, second; // the other two corners from the first one
            glm::vec2 uv, uvFirst, uvSecond;
            LibOpenNFS::TrackTextureAsset const *texture;
        };
        std::vector<Triangle> m_triangles;
        std::unordered_map<std::uint64_t, std::vector<std::uint32_t>> m_cells;

        template <class F> static void Cells(glm::vec3 low, glm::vec3 high, F visit) {
            for (auto x = std::int32_t(std::floor(low.x / Cell)); x <= std::int32_t(std::floor(high.x / Cell)); ++x)
                for (auto z = std::int32_t(std::floor(low.z / Cell)); z <= std::int32_t(std::floor(high.z / Cell)); ++z)
                    visit(std::uint64_t(std::uint32_t(x)) << 32 | std::uint32_t(z));
        }
        void Add(LibOpenNFS::Track const &track, LibOpenNFS::TrackEntity const &entity, glm::vec3 offset) {
            if (entity.blend == LibOpenNFS::TrackBlend::Additive) return;
            auto const &g = entity.geometry;
            for (std::size_t i = 0; i + 2 < g.m_vertices.size(); i += 3) {
                LibOpenNFS::TrackTextureAsset const *texture = nullptr;
                if (i < g.m_textureIndices.size())
                    if (auto const found = track.trackTextureAssets.find(g.m_textureIndices[i]); found != track.trackTextureAssets.end()) texture = &found->second;
                if (texture && texture->blend == LibOpenNFS::TrackBlend::Additive) continue; // shafts of light
                auto const a = g.m_vertices[i] + offset, b = g.m_vertices[i + 1] + offset, c = g.m_vertices[i + 2] + offset;
                auto const low = glm::min(a, glm::min(b, c)), high = glm::max(a, glm::max(b, c));
                if (!(high.x - low.x < 2000.f && high.z - low.z < 2000.f)) continue;
                Triangle triangle{a, b - a, c - a, {}, {}, {}, nullptr};
                if (texture && i + 2 < g.m_uvs.size() && texture->maxU > 0.f && texture->maxV > 0.f && texture->width && texture->height &&
                    texture->data.size() >= std::size_t(texture->width) * texture->height * 4) {
                    triangle.texture = texture;
                    triangle.uv = g.m_uvs[i];
                    triangle.uvFirst = g.m_uvs[i + 1] - g.m_uvs[i];
                    triangle.uvSecond = g.m_uvs[i + 2] - g.m_uvs[i];
                }
                auto const index = std::uint32_t(m_triangles.size());
                m_triangles.push_back(triangle);
                Cells(low, high, [&](std::uint64_t key) { m_cells[key].push_back(index); });
            }
        }
        static float Hit(Triangle const &t, glm::vec3 from, glm::vec3 way) {
            auto const p = glm::cross(way, t.second);
            float const size = glm::dot(t.first, p);
            if (std::abs(size) < 1e-7f) return 1.f;
            auto const s = from - t.corner;
            float const u = glm::dot(s, p) / size;
            if (u < 0.f || u > 1.f) return 1.f;
            auto const q = glm::cross(s, t.first);
            float const v = glm::dot(way, q) / size;
            if (v < 0.f || u + v > 1.f) return 1.f;
            float const at = glm::dot(t.second, q) / size;
            if (at < 0.f || at > 1.f) return 1.f;
            if (t.texture) { // as the shader does: thinner than .7 is not drawn
                // The picture may fill only a corner of its layer; the loaders keep .005 off its edge.
                auto const uv = (t.uv + t.uvFirst * u + t.uvSecond * v) / glm::vec2(t.texture->maxU + .005f, t.texture->maxV + .005f);
                auto const x = std::size_t((uv.x - std::floor(uv.x)) * float(t.texture->width)) % t.texture->width;
                auto const y = std::size_t((uv.y - std::floor(uv.y)) * float(t.texture->height)) % t.texture->height;
                if (t.texture->data[(y * t.texture->width + x) * 4 + 3] < 178) return 1.f;
            }
            return at;
        }
    };
}
