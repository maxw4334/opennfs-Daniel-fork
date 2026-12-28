#pragma once

#include "NFS3RoadGeometry.h"
#include <NFS4/PC/CollisionData.h>
#include <NFS4/PS1/RoadData.h>
#include <algorithm>
#include <bit>
#include <cmath>
#include <limits>
#include <unordered_map>

namespace OpenNFS::NFS3 {
    // Which far-off stretches of the lap run beside each row.
    inline void FindRowsBeside(std::vector<RoadRow> &rows) {
        std::vector<glm::vec3> centres;
        for (auto const &row : rows) centres.push_back(glm::vec3(row.center[0], row.center[1], row.center[2]) / 65536.f);
        auto const total = std::ptrdiff_t(rows.size());
        auto const around = [&](std::ptrdiff_t a, std::ptrdiff_t b) { auto const d = std::abs(a - b); return std::min(d, total - d); };
        std::vector<float> driven(rows.size() + 1);
        for (std::size_t i = 0; i < rows.size(); ++i) driven[i + 1] = driven[i] + glm::length(centres[(i + 1) % rows.size()] - centres[i]);
        for (std::ptrdiff_t i = 0; i < total; ++i)
            for (int n = 0; n < 4; ++n) {
                int found = -1;
                float least = 170.f;
                for (std::ptrdiff_t k = 0; k < total; ++k) {
                    if (around(i, k) <= 24 || std::ranges::any_of(rows[i].beside, [&](int other) { return around(other, k) <= 16; })) continue;
                    float const apart = glm::length(centres[k] - centres[i]);
                    float const way = std::abs(driven[k] - driven[i]);
                    if (apart > std::min(way, driven.back() - way) * .8f) continue; // merely further along
                    if (apart < least) { least = apart; found = int(k); }
                }
                if (found < 0) break;
                rows[i].beside.push_back(found);
            }
    }

    // High Stakes keeps the road's polygons in blocks of eight rows and searches a block with a byte grid. NFS III wants
    // them row by row, from side to side, each with its first edge towards the next row. Same surface, walls and roofs.
    inline std::vector<RoadRow> RoadsFromHighStakes(LibOpenNFS::NFS4::CollisionData const &data) {
        std::vector<RoadRow> rows(data.virtualRoad.size());
        auto const flat = [](glm::vec3 v) { return glm::vec2(v.x, v.z); };
        for (std::size_t i = 0; i < rows.size(); ++i) {
            auto const &source = data.virtualRoad[i];
            auto &row = rows[i];
            row.loose = true;
            row.center = ToFixed({source.refPt.x, source.refPt.y, source.refPt.z});
            row.leftLimit = std::abs(source.leftWall);
            row.rightLimit = std::abs(source.rightWall);
            if (i < data.ceilingHeights.size()) row.ceilingHeight = data.ceilingHeights[i];
            auto const left = std::uint8_t(source.unknown2[4] & 15), right = std::uint8_t(source.unknown2[4] >> 8 & 15);
            row.wallFlags = std::uint8_t(left << 4 | right);
            for (unsigned axis = 0; axis < 3; ++axis) {
                row.frame[axis] = source.right[axis];
                row.frame[3 + axis] = source.normal[axis];
                row.frame[6 + axis] = source.forward[axis];
            }
        }
        struct Placed { RoadPolygon polygon; float across; bool covered; };
        std::vector<std::vector<Placed>> placed(rows.size());
        std::unordered_map<std::uint16_t, std::shared_ptr<bool>> brokenObjects;
        for (std::size_t b = 0; b < data.blocks.size(); ++b) {
            auto const &block = data.blocks[b];
            std::size_t const first = b * 8, count = block.header.nPositions;
            auto obstacles = std::make_shared<std::vector<TrackObstacle>>();
            for (auto const &object : block.objectReferences) {
                int radius = std::bit_cast<std::int16_t>(object.unknown1);
                auto const type = std::uint8_t(object.collision & 3);
                if (!type) continue; // only drawn: cat's eyes, lane posts
                if (type == 1) radius >>= 1;
                if (type == 2) radius = std::bit_cast<std::int16_t>(std::uint16_t(radius * 2));
                auto &broken = brokenObjects[object.globalno];
                if (!broken) broken = std::make_shared<bool>(false);
                obstacles->push_back({{object.pt.x / 65536.f, object.pt.y / 65536.f, object.pt.z / 65536.f}, radius / 256.f, type, broken});
            }
            for (std::size_t i = first; i < std::min(first + count, rows.size()); ++i) rows[i].obstacles = obstacles;
            for (auto const &metadata : block.polygonRoad) {
                auto const &indices = block.polygons[4].at(metadata.vroadEntry);
                std::array<glm::vec3, 4> corners;
                for (unsigned v = 0; v < 4; ++v) corners[v] = block.vertices.at(indices.vertex[v]);
                auto const centre = (corners[0] + corners[1] + corners[2] + corners[3]) * .25f;
                // The row it belongs to begins it. Blocks may hold a strip of the row before or after their own.
                std::size_t best = first;
                float least = std::numeric_limits<float>::max();
                for (std::size_t k = 0; k < count + 2; ++k) {
                    std::size_t const r = (first + rows.size() + k - 1) % rows.size();
                    auto const &source = data.virtualRoad[r];
                    auto const offset = centre - source.refPt;
                    float const along = glm::dot(offset, source.forward), length = glm::length(flat(data.virtualRoad[(r + 1) % rows.size()].refPt - source.refPt));
                    float const score = std::abs(along - std::min(length, 40.f) * .5f) * 4.f + glm::length(flat(offset)) * .05f;
                    if (score < least) { least = score; best = r; }
                }
                auto const &row = data.virtualRoad[best];
                // Turn it until its first edge is the one towards the next row. The winding is the same in both games.
                unsigned turn = 0;
                float ahead = -std::numeric_limits<float>::max();
                for (unsigned v = 0; v < 4; ++v)
                    if (float const along = glm::dot((corners[v] + corners[(v + 1) % 4]) * .5f - centre, row.forward); along > ahead) { ahead = along; turn = v; }
                RoadPolygon polygon;
                for (unsigned v = 0; v < 4; ++v) {
                    auto const &p = corners[(v + turn) % 4];
                    polygon.vertices[v] = {p.x, p.y, p.z};
                }
                glm::vec3 const normal = glm::vec3(metadata.normal) / 32768.f, forward = glm::vec3(metadata.forward) / 32768.f, right = glm::cross(normal, forward);
                polygon.frame = {right.x, right.y, right.z, normal.x, normal.y, normal.z, forward.x, forward.y, forward.z};
                auto const surface = std::uint8_t(metadata.flags[4] & 31);
                polygon.flags = std::uint8_t(metadata.flags[4] & 0xc0) | (surface > 15 ? 1 : surface);
                placed[best].push_back({polygon, glm::dot(centre - row.refPt, row.right), (metadata.flags[4] & 0x20) != 0});
            }
        }
        for (std::size_t i = 0; i < rows.size(); ++i) {
            auto &list = placed[i];
            std::ranges::sort(list, {}, &Placed::across);
            if (std::ranges::count(list, true, &Placed::covered) * 2 > std::ptrdiff_t(list.size())) rows[i].wallFlags = 0x22; // the roof applies
            // Its second edge (corners 1 and 2) has to face the polygon before it in the list.
            if (!list.empty()) {
                auto const &p = list.front().polygon.vertices;
                auto const &r = data.virtualRoad[i].right;
                float const before = (p[1].x + p[2].x) * r.x + (p[1].z + p[2].z) * r.z, after = (p[3].x + p[0].x) * r.x + (p[3].z + p[0].z) * r.z;
                if (before > after) std::ranges::reverse(list);
            }
            for (auto const &item : list) rows[i].polygons.push_back(item.polygon);
        }
        FindRowsBeside(rows);
        return rows;
    }

    // The PlayStation game already keeps them row by row. Its limits are the edges of what can be driven on.
    inline std::vector<RoadRow> RoadsFromPS1HighStakes(LibOpenNFS::NFS4::PS1::RoadData const &data) {
        std::vector<RoadRow> rows(data.slices.size());
        for (std::size_t i = 0; i < rows.size(); ++i) {
            auto const &source = data.slices[i];
            auto &row = rows[i];
            row.loose = true;
            row.center = ToFixed({source.centre.x, source.centre.y, source.centre.z});
            // The stored directions are bytes; the physics needs a square frame.
            auto const forward = glm::normalize(source.forward - source.normal * glm::dot(source.forward, source.normal));
            auto right = glm::cross(source.normal, forward);
            if (glm::dot(right, source.right) < 0) right = -right;
            row.frame = {right.x, right.y, right.z, source.normal.x, source.normal.y, source.normal.z, forward.x, forward.y, forward.z};
            unsigned covered = 0;
            float least = 0, most = 0;
            struct Placed { RoadPolygon polygon; float across; };
            std::vector<Placed> placed;
            for (auto const &quad : source.quads) {
                auto const centre = (quad.corners[0] + quad.corners[1] + quad.corners[2] + quad.corners[3]) * .25f;
                auto along = [&](unsigned v) { return glm::dot((quad.corners[v] + quad.corners[(v + 1) % 4]) * .5f - centre, forward); };
                // As in the PC tracks: the first edge faces the next row, and the corners go round one way.
                auto corners = quad.corners;
                auto normal = glm::cross(corners[2] - corners[0], corners[3] - corners[1]);
                if (glm::dot(normal, normal) < 1e-6f) continue; // no ground at all
                // Seen from above: ahead on the right, ahead on the left, behind on the left, behind on the right.
                bool const flip = normal.y > 0;
                unsigned first = 0;
                for (unsigned v = 1; v < 4; ++v)
                    if (along(v) > along(first)) first = v;
                normal = glm::normalize(flip ? normal : -normal);
                RoadPolygon polygon;
                for (unsigned v = 0; v < 4; ++v) {
                    auto const &p = corners[flip ? (first + 5 - v) % 4 : (first + v) % 4];
                    polygon.vertices[v] = {p.x, p.y, p.z};
                }
                auto const ahead = glm::normalize(forward - normal * glm::dot(forward, normal));
                auto const side = glm::cross(normal, ahead);
                polygon.frame = {side.x, side.y, side.z, normal.x, normal.y, normal.z, ahead.x, ahead.y, ahead.z};
                auto const surface = std::uint8_t(quad.surface & 31);
                polygon.flags = std::uint8_t(quad.surface & 0xc0) | (surface > 15 ? 1 : surface);
                covered += (quad.surface & 0x20) != 0;
                for (auto const &corner : corners) {
                    float const across = glm::dot(corner - source.centre, right);
                    least = std::min(least, across);
                    most = std::max(most, across);
                }
                placed.push_back({polygon, glm::dot(centre - source.centre, right)});
            }
            row.leftLimit = std::max(source.leftLimit, -least);
            row.rightLimit = std::max(source.rightLimit, most);
            row.wallFlags = covered * 2 > placed.size() ? 0x22 : 0x44;
            std::ranges::sort(placed, {}, &Placed::across);
            if (!placed.empty()) {
                auto const &p = placed.front().polygon.vertices; // the edge between corners 1 and 2 faces the polygon before
                if ((p[1].x + p[2].x) * right.x + (p[1].z + p[2].z) * right.z > (p[3].x + p[0].x) * right.x + (p[3].z + p[0].z) * right.z) std::ranges::reverse(placed);
            }
            for (auto const &item : placed) row.polygons.push_back(item.polygon);
        }
        for (std::size_t b = 0; b < data.objects.size(); ++b) {
            auto obstacles = std::make_shared<std::vector<TrackObstacle>>();
            for (auto const &object : data.objects[b])
                if (object.type) obstacles->push_back({{object.position.x, object.position.y, object.position.z}, object.radius, object.type, std::make_shared<bool>(false)});
            auto const end = b + 1 < data.firstSlice.size() ? data.firstSlice[b + 1] : rows.size();
            for (std::size_t i = data.firstSlice[b]; i < end; ++i) rows[i].obstacles = obstacles;
        }
        FindRowsBeside(rows);
        return rows;
    }
}
